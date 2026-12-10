#include "CardDav.h"

#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <utility>
#include <vector>

namespace
{

const DWORD MAX_CHUNK = 4u * 1024u * 1024u;	// sanity limit for one read (address books are far smaller)
const size_t MAX_TOTAL = 32u * 1024u * 1024u;	// sanity limit for a whole response

/** \brief Sessions with a request in progress, so that Stop can abort them instead of waiting for a timeout */
class ActiveSessions
{
public:
	ActiveSessions(void) { InitializeCriticalSection(&cs); }
	~ActiveSessions(void) { DeleteCriticalSection(&cs); }
	void Add(HINTERNET h)
	{
		EnterCriticalSection(&cs);
		v.push_back(h);
		LeaveCriticalSection(&cs);
	}
	/** \return true if h was still registered (the caller closes it); false: AbortAll closed it already */
	bool Remove(HINTERNET h)
	{
		bool found = false;
		EnterCriticalSection(&cs);
		for (size_t i = 0; i < v.size(); i++)
		{
			if (v[i] == h)
			{
				v.erase(v.begin() + i);
				found = true;
				break;
			}
		}
		LeaveCriticalSection(&cs);
		return found;
	}
	void AbortAll(void)
	{
		std::vector<HINTERNET> handles;
		EnterCriticalSection(&cs);
		handles.swap(v);
		LeaveCriticalSection(&cs);
		// closed outside the lock: closing may wait for the call in progress, and that call's thread needs the lock
		for (size_t i = 0; i < handles.size(); i++)
			WinHttpCloseHandle(handles[i]);		// pending calls of that session fail at once
	}
private:
	CRITICAL_SECTION cs;
	std::vector<HINTERNET> v;
};

ActiveSessions g_active;

const char ADDRESSBOOK_QUERY[] =
	"<?xml version=\"1.0\" encoding=\"utf-8\" ?>\r\n"
	"<C:addressbook-query xmlns:D=\"DAV:\" xmlns:C=\"urn:ietf:params:xml:ns:carddav\">\r\n"
	"  <D:prop><D:getetag/><C:address-data/></D:prop>\r\n"
	"</C:addressbook-query>\r\n";

const char REPORT_HEADERS[] = "Depth: 1\r\nContent-Type: application/xml; charset=utf-8\r\nAccept: application/xml\r\n";
const char VCARD_HEADERS[] = "Content-Type: text/vcard; charset=utf-8\r\n";

std::wstring ToWide(const std::string &s)
{
	if (s.empty())
		return std::wstring();
	const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), NULL, 0);
	if (n <= 0)
		return std::wstring();
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
	return w;
}

std::string Base64(const std::string &in)
{
	DWORD len = 0;
	if (!CryptBinaryToStringA(reinterpret_cast<const BYTE*>(in.data()), static_cast<DWORD>(in.size()),
		CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, NULL, &len) || len == 0)
		return std::string();
	std::string out(len, '\0');
	CryptBinaryToStringA(reinterpret_cast<const BYTE*>(in.data()), static_cast<DWORD>(in.size()),
		CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, &out[0], &len);
	out.resize(strlen(out.c_str()));	// length of the text, whether or not len counted the NUL
	return out;
}

std::string ErrorText(const char *what)
{
	char buf[128];
	snprintf(buf, sizeof(buf), "%s failed (error %lu)", what, static_cast<unsigned long>(GetLastError()));
	return buf;
}

/** \brief https://host:port/path -> parts for WinHttpConnect / WinHttpOpenRequest */
bool SplitUrl(const std::string &url, std::wstring &host, INTERNET_PORT &port, std::wstring &path, bool &secure)
{
	const std::wstring w = ToWide(url);
	URL_COMPONENTSW uc;
	memset(&uc, 0, sizeof(uc));
	uc.dwStructSize = sizeof(uc);
	uc.dwSchemeLength = static_cast<DWORD>(-1);
	uc.dwHostNameLength = static_cast<DWORD>(-1);
	uc.dwUrlPathLength = static_cast<DWORD>(-1);
	uc.dwExtraInfoLength = static_cast<DWORD>(-1);
	if (!WinHttpCrackUrl(w.c_str(), static_cast<DWORD>(w.size()), 0, &uc))
		return false;
	if (uc.nScheme != INTERNET_SCHEME_HTTPS && uc.nScheme != INTERNET_SCHEME_HTTP)
		return false;
	secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
	host.assign(uc.lpszHostName, uc.dwHostNameLength);
	port = uc.nPort;
	path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
	if (uc.dwExtraInfoLength)
		path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
	if (path.empty())
		path = L"/";
	return true;
}

std::string XmlUnescape(const std::string &in)
{
	std::string out;
	for (size_t i = 0; i < in.size(); i++)
	{
		if (in[i] == '&')
		{
			const size_t semi = in.find(';', i);
			if (semi != std::string::npos && semi - i <= 6)
			{
				const std::string ent = in.substr(i + 1, semi - i - 1);
				if (ent == "amp") { out += '&'; i = semi; continue; }
				if (ent == "lt") { out += '<'; i = semi; continue; }
				if (ent == "gt") { out += '>'; i = semi; continue; }
				if (ent == "quot") { out += '"'; i = semi; continue; }
				if (ent == "apos") { out += '\''; i = semi; continue; }
			}
		}
		out += in[i];
	}
	return out;
}

/** \brief Contents of every <card:address-data> element (CDATA or escaped text) */
void ExtractAddressData(const std::string &xml, std::vector<std::string> &out)
{
	size_t pos = 0;
	while ((pos = xml.find("address-data", pos)) != std::string::npos)
	{
		const size_t lt = xml.rfind('<', pos);
		const size_t gt = xml.find('>', pos);
		if (lt == std::string::npos || gt == std::string::npos)
			break;
		const bool closing = lt + 1 < xml.size() && xml[lt + 1] == '/';
		const bool selfClosing = xml[gt - 1] == '/';
		if (closing || selfClosing)
		{
			pos = gt + 1;
			continue;
		}
		const size_t start = gt + 1;
		const size_t end = xml.find("address-data>", start);	// closing tag "</prefix:address-data>"
		if (end == std::string::npos)
			break;
		const size_t close = xml.rfind("</", end);
		if (close == std::string::npos || close < start)
			break;
		std::string content = xml.substr(start, close - start);
		size_t b = content.find_first_not_of(" \t\r\n");
		size_t e = content.find_last_not_of(" \t\r\n");
		if (b == std::string::npos)
		{
			pos = end + 13;
			continue;
		}
		content = content.substr(b, e - b + 1);
		if (content.compare(0, 9, "<![CDATA[") == 0 && content.size() >= 12 &&
			content.compare(content.size() - 3, 3, "]]>") == 0)
			out.push_back(content.substr(9, content.size() - 12));
		else
			out.push_back(XmlUnescape(content));
		pos = end + 13;
	}
}

/** \brief Text between <prefix:name>...</prefix:name> inside xml (first occurrence), XML-unescaped */
std::string ElementText(const std::string &xml, const std::string &name)
{
	size_t pos = 0;
	while ((pos = xml.find(name, pos)) != std::string::npos)
	{
		const size_t lt = xml.rfind('<', pos);
		const size_t gt = xml.find('>', pos);
		if (lt == std::string::npos || gt == std::string::npos || xml[lt + 1] == '/' || xml[gt - 1] == '/')
		{
			pos = pos + name.size();
			continue;
		}
		const size_t end = xml.find('<', gt + 1);
		if (end == std::string::npos)
			return std::string();
		std::string text = xml.substr(gt + 1, end - gt - 1);
		const size_t b = text.find_first_not_of(" \t\r\n");
		const size_t e = text.find_last_not_of(" \t\r\n");
		return b == std::string::npos ? std::string() : XmlUnescape(text.substr(b, e - b + 1));
	}
	return std::string();
}

/** \brief One <response> of a multistatus: href, ETag and vCard text */
struct Response
{
	std::string href;
	std::string etag;
	std::string data;
};

/** \brief Split the multistatus into its <response> elements (any namespace prefix) */
std::vector<Response> ParseResponses(const std::string &xml)
{
	// ranges of CDATA sections: vCard text in there must not be taken for XML elements
	std::vector<std::pair<size_t, size_t> > cdata;
	for (size_t c = 0; (c = xml.find("<![CDATA[", c)) != std::string::npos; )
	{
		size_t e = xml.find("]]>", c);
		e = e == std::string::npos ? xml.size() : e + 3;
		cdata.push_back(std::make_pair(c, e));
		c = e;
	}

	std::vector<size_t> starts;
	size_t pos = 0;
	while ((pos = xml.find("response", pos)) != std::string::npos)
	{
		bool inCdata = false;
		for (size_t k = 0; k < cdata.size() && !inCdata; k++)
			inCdata = pos >= cdata[k].first && pos < cdata[k].second;
		if (inCdata)
		{
			pos += 8;
			continue;
		}
		const bool opening = pos > 0 && (xml[pos - 1] == '<' || xml[pos - 1] == ':') &&
			pos + 8 < xml.size() && (xml[pos + 8] == '>' || xml[pos + 8] == ' ');
		const bool closing = pos >= 2 && xml[pos - 2] == '/' ;
		if (opening && !closing && (xml[pos - 1] == ':' || xml[pos - 1] == '<'))
		{
			// the '<' of the element is before the prefix: <D:response> or <response>
			const size_t lt = xml.rfind('<', pos);
			if (lt != std::string::npos && xml[lt + 1] != '/')
				starts.push_back(lt);
		}
		pos += 8;
	}
	std::vector<Response> out;
	for (size_t i = 0; i < starts.size(); i++)
	{
		const size_t end = i + 1 < starts.size() ? starts[i + 1] : xml.size();
		const std::string block = xml.substr(starts[i], end - starts[i]);
		Response r;
		r.href = ElementText(block, "href");
		r.etag = ElementText(block, "getetag");
		std::vector<std::string> data;
		ExtractAddressData(block, data);
		if (data.empty())
			continue;
		r.data = data[0];
		out.push_back(r);
	}
	return out;
}

/** \brief href from a response: usually a path; some servers send an absolute URL */
std::string HrefPath(const std::string &href)
{
	const size_t scheme = href.find("://");
	if (scheme == std::string::npos || scheme > 8)
		return href;
	const size_t slash = href.find('/', scheme + 3);
	return slash == std::string::npos ? std::string("/") : href.substr(slash);
}

/** \brief Path of the collection (URL without scheme and host): "/tomek/contacts/" */
std::string CollectionPath(const std::string &url)
{
	const size_t scheme = url.find("://");
	const size_t slash = url.find('/', scheme == std::string::npos ? 0 : scheme + 3);
	std::string path = slash == std::string::npos ? std::string("/") : url.substr(slash);
	if (path.empty() || path[path.size() - 1] != '/')
		path += '/';
	return path;
}

/** \brief One request to the server; status: HTTP status code, response: body */
bool Request(const Config &cfg, const char *method, const std::string &extraHeaders, const std::wstring &host,
	INTERNET_PORT port, const std::wstring &path, bool secure, const std::string &body, std::string &response,
	DWORD &status, std::string &error)
{
	HINTERNET session = WinHttpOpen(L"tSIP-CardDAV/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
		WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if (!session)
	{
		error = ErrorText("WinHttpOpen");
		return false;
	}
	const DWORD ms = (cfg.timeoutSec ? (cfg.timeoutSec > 120 ? 120 : cfg.timeoutSec) : 20) * 1000;
	WinHttpSetTimeouts(session, ms, ms, ms, ms);
	g_active.Add(session);

	const std::wstring wmethod = ToWide(method);
	HINTERNET conn = WinHttpConnect(session, host.c_str(), port, 0);
	HINTERNET req = conn ? WinHttpOpenRequest(conn, wmethod.c_str(), path.c_str(), NULL, WINHTTP_NO_REFERER,
		WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0) : NULL;
	if (!req)
	{
		error = ErrorText("WinHttpConnect / WinHttpOpenRequest");
		if (g_active.Remove(session))
		{
			if (conn) WinHttpCloseHandle(conn);
			WinHttpCloseHandle(session);
		}
		return false;
	}

	std::string headers = extraHeaders;
	if (!cfg.username.empty() || !cfg.password.empty())
		headers += "Authorization: Basic " + Base64(cfg.username + ":" + cfg.password) + "\r\n";
	const std::wstring wheaders = ToWide(headers);

	BOOL ok = WinHttpSendRequest(req, wheaders.c_str(), static_cast<DWORD>(-1L),
		const_cast<char*>(body.data()), static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
	if (ok)
		ok = WinHttpReceiveResponse(req, NULL);
	if (ok)
	{
		DWORD code = 0, size = sizeof(code);
		WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
			WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
		status = code;
	}
	while (ok)
	{
		DWORD avail = 0;
		if (!WinHttpQueryDataAvailable(req, &avail))
		{
			ok = FALSE;
			break;
		}
		if (avail == 0)
			break;
		if (avail > MAX_CHUNK)
		{
			error = "HTTP response chunk too large";
			ok = FALSE;
			break;
		}
		std::vector<char> buf(avail);
		DWORD got = 0;
		if (!WinHttpReadData(req, &buf[0], avail, &got))
		{
			ok = FALSE;
			break;
		}
		if (response.size() + got > MAX_TOTAL)
		{
			error = "HTTP response too large";
			ok = FALSE;
			break;
		}
		response.append(&buf[0], got);
	}

	if (g_active.Remove(session))
	{
		if (!ok && error.empty())
			error = ErrorText("HTTP request");
		WinHttpCloseHandle(req);
		WinHttpCloseHandle(conn);
		WinHttpCloseHandle(session);
	}
	else		// AbortRequests closed the session (and with it req and conn)
	{
		ok = FALSE;
		error = "request cancelled";
	}
	return ok != FALSE;
}

}	// namespace

void AbortRequests(void)
{
	g_active.AbortAll();
}

bool FetchAddressBook(const Config &cfg, std::vector<VCardContact> &out, std::string &error)
{
	out.clear();
	std::wstring host, path;
	INTERNET_PORT port = 0;
	bool secure = false;
	if (!SplitUrl(cfg.url, host, port, path, secure))
	{
		error = "invalid URL (http:// or https:// expected)";
		return false;
	}

	std::string xml;
	DWORD status = 0;
	if (!Request(cfg, "REPORT", REPORT_HEADERS, host, port, path, secure, ADDRESSBOOK_QUERY, xml, status, error))
		return false;
	if (status != 200 && status != 207)
	{
		char buf[96];
		snprintf(buf, sizeof(buf), "HTTP %lu (wrong URL, or wrong user / password?)", static_cast<unsigned long>(status));
		error = buf;
		return false;
	}

	const std::vector<Response> responses = ParseResponses(xml);
	for (size_t i = 0; i < responses.size(); i++)
	{
		const size_t first = out.size();
		ParseVCards(responses[i].data, out);
		for (size_t k = first; k < out.size(); k++)
		{
			out[k].href = HrefPath(responses[i].href);
			out[k].etag = responses[i].etag;
		}
	}
	return true;
}

bool SaveContact(const Config &cfg, const VCardContact &orig, const VCardContact &edited, bool isNew, std::string &error)
{
	std::wstring host, path;
	INTERNET_PORT port = 0;
	bool secure = false;
	if (!SplitUrl(cfg.url, host, port, path, secure))
	{
		error = "invalid URL (http:// or https:// expected)";
		return false;
	}

	std::string target, body, extra = VCARD_HEADERS;
	if (isNew)
	{
		// new UID; If-None-Match: * makes the server refuse to overwrite an existing vCard
		char uid[64];
		snprintf(uid, sizeof(uid), "%08lx-%08lx-%04lx", static_cast<unsigned long>(time(NULL)),
			static_cast<unsigned long>(GetTickCount()), static_cast<unsigned long>(rand() & 0xFFFF));
		target = CollectionPath(cfg.url) + uid + ".vcf";
		body = BuildVCard(edited, uid);
		extra += "If-None-Match: *\r\n";
	}
	else
	{
		if (orig.href.empty())
		{
			error = "this contact has no address on the server (list is not up to date)";
			return false;
		}
		target = orig.href;
		body = UpdateVCard(orig, edited);
		if (orig.etag.empty())
		{
			error = "the server did not send an ETag for this contact, so a safe update is not possible";
			return false;
		}
		extra += "If-Match: " + orig.etag + "\r\n";		// the server refuses (412) if the contact changed since it was read
	}

	const std::wstring wtarget = ToWide(target);
	std::string response;
	DWORD status = 0;
	if (!Request(cfg, "PUT", extra, host, port, wtarget, secure, body, response, status, error))
		return false;
	if (status == 201 || status == 204 || status == 200)
		return true;
	char buf[160];
	if (status == 412)
		snprintf(buf, sizeof(buf), "The contact was changed or created on the server (HTTP 412). Reload the list and try again.");
	else
		snprintf(buf, sizeof(buf), "HTTP %lu from the server (wrong user / password, or no permission?)",
			static_cast<unsigned long>(status));
	error = buf;
	return false;
}

bool DeleteContact(const Config &cfg, const VCardContact &c, std::string &error)
{
	std::wstring host, path;
	INTERNET_PORT port = 0;
	bool secure = false;
	if (!SplitUrl(cfg.url, host, port, path, secure))
	{
		error = "invalid URL (http:// or https:// expected)";
		return false;
	}
	if (c.href.empty())
	{
		error = "this contact has no address on the server (list is not up to date)";
		return false;
	}
	if (c.etag.empty())
	{
		error = "the server did not send an ETag for this contact, so a safe delete is not possible";
		return false;
	}
	const std::string extra = "If-Match: " + c.etag + "\r\n";		// the server refuses (412) if the contact changed

	std::string response;
	DWORD status = 0;
	if (!Request(cfg, "DELETE", extra, host, port, ToWide(c.href), secure, std::string(), response, status, error))
		return false;
	if (status == 200 || status == 204)
		return true;
	char buf[160];
	if (status == 412)
		snprintf(buf, sizeof(buf), "The contact was changed on the server (HTTP 412). Nothing was deleted; the list is synced again.");
	else
		snprintf(buf, sizeof(buf), "HTTP %lu from the server (wrong user / password, or no permission?)",
			static_cast<unsigned long>(status));
	error = buf;
	return false;
}
