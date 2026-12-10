#include "Config.h"

#include <json/json.h>
#include <windows.h>
#include <wincrypt.h>
#include <cstring>
#include <cstdio>
#include <vector>

namespace
{

const char ENTROPY[] = "tSIP-plugin-CardDAV";

/** \brief Base64 text of DPAPI-encrypted password ("" for empty password) */
std::string ProtectPassword(const std::string &plain)
{
	if (plain.empty())
		return std::string();
	DATA_BLOB in, out, entropy;
	in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()));
	in.cbData = static_cast<DWORD>(plain.size());
	entropy.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(ENTROPY));
	entropy.cbData = sizeof(ENTROPY) - 1;
	if (!CryptProtectData(&in, L"tSIP CardDAV plugin", &entropy, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out))
		return std::string();
	DWORD len = 0;
	std::string b64;
	if (CryptBinaryToStringA(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, NULL, &len) && len > 0)
	{
		b64.resize(len);
		CryptBinaryToStringA(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, &b64[0], &len);
		b64.resize(strlen(b64.c_str()));	// length of the text, whether or not len counted the NUL
	}
	SecureZeroMemory(out.pbData, out.cbData);
	LocalFree(out.pbData);
	return b64;
}

std::string UnprotectPassword(const std::string &b64)
{
	if (b64.empty())
		return std::string();
	DWORD len = 0;
	if (!CryptStringToBinaryA(b64.c_str(), 0, CRYPT_STRING_BASE64, NULL, &len, NULL, NULL))
		return std::string();
	std::vector<BYTE> bin(len);
	if (!CryptStringToBinaryA(b64.c_str(), 0, CRYPT_STRING_BASE64, &bin[0], &len, NULL, NULL))
		return std::string();
	DATA_BLOB in, out, entropy;
	in.pbData = &bin[0];
	in.cbData = len;
	entropy.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(ENTROPY));
	entropy.cbData = sizeof(ENTROPY) - 1;
	if (!CryptUnprotectData(&in, NULL, &entropy, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out))
		return std::string();
	std::string plain(reinterpret_cast<char*>(out.pbData), out.cbData);
	SecureZeroMemory(out.pbData, out.cbData);
	LocalFree(out.pbData);
	return plain;
}

/** \brief Number in 1..max; anything else (missing, text, negative, 0, too big) gives the default / the limit */
unsigned int ClampedUInt(const Json::Value &v, unsigned int def, unsigned int max)
{
	if (!v.isNumeric())
		return def;
	const double d = v.asDouble();
	if (d < 1)
		return def;
	return d > max ? max : static_cast<unsigned int>(d);
}

std::wstring WidePath(const std::string &utf8)
{
	const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, NULL, 0);
	if (n <= 1)
		return std::wstring();
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &w[0], n);
	w.resize(n - 1);
	return w;
}

}	// namespace

Config::Config(void): syncIntervalMin(60), timeoutSec(20), plainPasswordFound(false)
{}

int Config::Load(const std::string &path)
{
	FILE *f = _wfopen(WidePath(path).c_str(), L"rb");
	if (!f)
		return LOAD_NOT_FOUND;
	std::string content;
	char buf[4096];
	size_t got;
	while ((got = fread(buf, 1, sizeof(buf), f)) > 0 && content.size() < 1024 * 1024)
		content.append(buf, got);
	fclose(f);
	Json::Value root;
	Json::Reader reader;
	if (!reader.parse(content, root) || !root.isObject())
		return LOAD_INVALID;

	// every value is type-checked: a hand-edited file must not throw inside the host process
	url = root["url"].isString() ? root["url"].asString() : std::string();
	{
		const size_t b = url.find_first_not_of(" \t\r\n");		// a hand-edited value may carry blanks or a line break
		const size_t e = url.find_last_not_of(" \t\r\n");
		url = b == std::string::npos ? std::string() : url.substr(b, e - b + 1);
	}
	username = root["username"].isString() ? root["username"].asString() : std::string();
	plainPasswordFound = false;
	password.clear();
	if (root["passwordDpapi"].isString())
	{
		password = UnprotectPassword(root["passwordDpapi"].asString());
	}
	else if (root["password"].isString())
	{
		password = root["password"].asString();	// plain text written by hand
		plainPasswordFound = !password.empty();
	}
	syncIntervalMin = ClampedUInt(root["syncIntervalMin"], 60, MAX_INTERVAL_MIN);
	timeoutSec = ClampedUInt(root["timeoutSec"], 20, MAX_TIMEOUT_SEC);
	return LOAD_OK;
}

int Config::Save(const std::string &path) const
{
	Json::Value root(Json::objectValue);
	root["url"] = url;
	root["username"] = username;
	root["passwordDpapi"] = ProtectPassword(password);
	root["syncIntervalMin"] = syncIntervalMin;
	root["timeoutSec"] = timeoutSec;
	Json::StyledWriter writer;
	const std::string text = writer.write(root);
	FILE *f = _wfopen(WidePath(path).c_str(), L"wb");
	if (!f)
		return -1;
	const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
	return (fclose(f) == 0 && ok) ? 0 : -1;
}
