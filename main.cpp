/** \file
	\brief tSIP CardDAV plugin - plugin interface v2 entry point

	"CardDAV" page in the main tSIP window: search in the address book, call / message numbers.
	Caller name resolution (tSIP name provider, "resolve_name" event) from the same index.
	Contacts are fetched in a background thread (Sync.cpp), kept in memory (Index.cpp). See README.md.
*/

#include "CardDav.h"
#include "Config.h"
#include "Busy.h"
#include "ContactDialog.h"
#include "Host.h"
#include "Index.h"
#include "Page.h"
#include "SettingsDialog.h"
#include "Sync.h"
#include "tSIP_plugin_v2.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{

const struct TSIP_HOST_API *host = NULL;

std::wstring ToWideUtf8(const std::string &utf8)
{
	const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, NULL, 0);
	if (n <= 1)
		return std::wstring();
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &w[0], n);
	w.resize(n - 1);
	return w;
}

std::string ToUtf8(const wchar_t *w)
{
	const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
	if (n <= 1)
		return std::string();
	std::string s(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, NULL, NULL);
	s.resize(n - 1);
	return s;
}

/** \brief Config file location (UTF-8): tSIP profile directory as reported by host */
std::string DetermineConfigPath(void)
{
	Json::Value result;
	if (HostInvoke("GetAppInfo", Json::Value(Json::objectValue), result) == TSIP_OK &&
		result["profileDir"].isString() && !result["profileDir"].asString().empty())
	{
		return result["profileDir"].asString() + "\\CardDAV.cfg";
	}
	wchar_t path[MAX_PATH] = {0};
	HMODULE self = NULL;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&DetermineConfigPath), &self);
	GetModuleFileNameW(self, path, MAX_PATH - 5);
	std::string p = ToUtf8(path);
	size_t dot = p.find_last_of('.');
	if (dot != std::string::npos)
		p.erase(dot);
	return p + ".cfg";
}

/** \brief Number as stored in the address book ("+48 22 123-45-67", "(022) 1234567") -> dial string:
	digits and + * # only; text without digits (e.g. SIP URI) is passed unchanged */
std::string DialString(const std::string &stored)
{
	if (stored.find('@') != std::string::npos || stored.compare(0, 4, "sip:") == 0)
		return stored;
	const std::string number = WithoutBracketedTrunk(stored);		// "+49 (0) 30 123" is dialled as +4930123
	std::string out;
	for (size_t i = 0; i < number.size(); i++)
	{
		const char c = number[i];
		if ((c >= '0' && c <= '9') || c == '*' || c == '#' || (c == '+' && out.empty()))
			out += c;
	}
	return out.empty() ? number : out;
}

/** \brief URL for the log: without "user:password@" */
std::string UrlForLog(const std::string &url)
{
	const size_t scheme = url.find("://");
	if (scheme == std::string::npos)
		return url;
	const size_t at = url.find('@', scheme + 3);
	const size_t slash = url.find('/', scheme + 3);
	if (at == std::string::npos || (slash != std::string::npos && at > slash))
		return url;
	return url.substr(0, scheme + 3) + url.substr(at + 1);
}

class Plugin: public Page::Actions
{
public:
	Plugin(void): started(false), configured(false), pageId(0)
	{}

	int Start(void)
	{
		started = true;
		configPath = DetermineConfigPath();
		const int loadStatus = config.Load(configPath);
		if (loadStatus == Config::LOAD_INVALID)
			HostLog("config file %s is invalid (not a JSON object?) - fix or delete it", configPath.c_str());
		else if (loadStatus == Config::LOAD_NOT_FOUND)
			HostLog("no config file %s - open plugin settings to create it", configPath.c_str());
		else if (config.plainPasswordFound && config.Save(configPath) != 0)		// writes a hand-typed password encrypted
			HostLog("cannot save %s", configPath.c_str());		// (never re-saved otherwise: a failed decrypt must not wipe the stored password)

		// set before the page is created: creating it runs the first search, which reads this flag
		configured = loadStatus == Config::LOAD_OK && !config.url.empty();
		index.Replace(std::vector<VCardContact>());		// nothing from a previous run / another address book
		// sync starts before the page is created, so the page shows "Syncing..." from the start.
		// The page is optional: without it (old tSIP) the address book still gives caller names.
		if (!configured)
			HostLog("address book URL not set in %s", configPath.c_str());
		else
		{
			if (!sync.Start(config, &index))
				HostLog("cannot start sync thread");
		}

		Json::Value params(Json::objectValue), result;
		params["caption"] = "CardDAV";
		const int status = HostInvoke("AddMainPage", params, result);
		if (status != TSIP_OK || !result["hwnd"].isNumeric())
		{
			HostLog("cannot add the page to the main window (status %d) - tSIP version too old? Caller names still work.", status);
		}
		else
		{
			pageId = result["pageId"].asInt();
			HWND parent = reinterpret_cast<HWND>(static_cast<UINT_PTR>(result["hwnd"].asUInt()));
			if (!page.Create(parent, result.get("width", 400).asInt(), result.get("height", 300).asInt(), this))
			{
				HostLog("cannot create the window of the page. Caller names still work.");
				RemovePage();
			}
		}
		if (configured && sync.IsRunning())
			HostLog("started, address book %s", UrlForLog(config.url).c_str());
		return 0;
	}

	int Stop(void)
	{
		started = false;
		sync.Stop();
		page.Destroy();
		RemovePage();
		return 0;
	}

	void ShowSettings(HWND parent)
	{
		if (configPath.empty())
			configPath = DetermineConfigPath();
		Config cfg;
		const int loadStatus = cfg.Load(configPath);
		if (loadStatus == Config::LOAD_INVALID)
		{
			MessageBoxW(parent, (L"Config file " + ToWideUtf8(configPath) + L" is invalid.\nFix it or delete it.").c_str(),
				L"CardDAV plugin settings", MB_ICONWARNING);
			return;
		}

		if (!SettingsDialog::Show(parent, cfg, [this]() {
				if (started)
				{
					HostLog("sync requested from settings");
					sync.SyncNow();
				}
			}))
			return;
		if (cfg.Save(configPath) != 0)
		{
			MessageBoxW(parent, (L"Failed to save " + ToWideUtf8(configPath)).c_str(), L"CardDAV plugin settings", MB_ICONERROR);
			return;
		}
		HostLog("settings saved to %s", configPath.c_str());
		if (started)
		{
			Json::Value result;
			if (HostInvoke("RestartPlugin", Json::Value(Json::objectValue), result) != TSIP_OK)
				MessageBoxA(parent, "Settings saved. Disable and enable the plugin to apply them.", "CardDAV plugin settings", MB_ICONINFORMATION);
		}
	}

	void OnResolveName(const char *json)
	{
		if (!json)
			return;
		Json::Value req;
		Json::Reader reader;
		if (!reader.parse(json, req) || !req.isObject())
			return;
		const int requestId = req.get("requestId", 0).asInt();
		std::string number = req.get("number", "").asString();
		if (NormalizeNumber(number).empty())
			number = req.get("uri", "").asString();

		std::string name;
		const bool found = configured && index.Lookup(number, name);
		Json::Value params(Json::objectValue), result;
		params["requestId"] = requestId;
		if (found)
			params["name"] = name;
		else
			params["found"] = false;
		const int status = HostInvoke("SetResolvedName", params, result);
		if (found)
			HostLog("resolve_name %d: \"%s\"%s", requestId, name.c_str(), status == TSIP_OK ? "" : " - not accepted");
	}

	// Page::Actions (GUI thread)
	virtual void Search(const std::string &text, std::vector<ContactRow> &rows, std::string &status)
	{
		if (!configured)
		{
			rows.clear();
			status = StatusText();
			return;
		}
		index.Search(text, MAX_ROWS, rows);
		if (index.Size() == 0)
		{
			status = sync.StatusText();		// nothing synced yet: "Syncing..." / "Last sync failed: ..."
			return;
		}
		char buf[64];
		if (rows.empty())
			snprintf(buf, sizeof(buf), "Nothing found.");
		else if (rows.size() >= MAX_ROWS)
			snprintf(buf, sizeof(buf), "First %u contacts - refine search.", static_cast<unsigned int>(rows.size()));
		else
			snprintf(buf, sizeof(buf), "%u contact(s).", static_cast<unsigned int>(rows.size()));
		status = std::string(buf) + " " + sync.StatusText();
	}

	virtual void Call(const std::string &name, const std::string &number)
	{
		Json::Value params(Json::objectValue), result;
		params["target"] = DialString(number);	// current account
		HostLog("call %s (%s)", params["target"].asString().c_str(), name.c_str());
		const int status = HostInvoke("Call", params, result);
		if (status != TSIP_OK)
			HostLog("call failed: %s", result.get("error", "error").asString().c_str());
	}

	virtual void Message(const std::string &name, const std::string &number)
	{
		Json::Value params(Json::objectValue), result;
		params["target"] = DialString(number);
		params["open"] = true;
		HostLog("message window for %s (%s)", params["target"].asString().c_str(), name.c_str());
		const int status = HostInvoke("SendMessage", params, result);
		if (status != TSIP_OK)
			HostLog("message window not opened: %s", result.get("error", "error").asString().c_str());
	}

	/** \brief Save one contact to the server, then fetch the address book again (the server is the truth) */
	std::string SaveToServer(const VCardContact &orig, const VCardContact &edited, bool isNew)
	{
		std::string error;
		const bool ok = SaveContact(config, orig, edited, isNew, error);
		if (!ok)
			HostLog("save contact failed: %s", error.c_str());
		else
			HostLog("contact saved");
		sync.SyncNow();
		return ok ? std::string() : error;
	}

	virtual void AddContact(HWND owner)
	{
		if (!configured)
		{
			MessageBoxA(owner, "Set the address book first (Settings / Plugins / CardDAV).", "CardDAV", MB_ICONINFORMATION);
			return;
		}
		VCardContact contact;
		const VCardContact orig;
		ContactDialog::Show(owner, contact, true, [this, orig](const VCardContact &edited) {
			return SaveToServer(orig, edited, true);
		});
	}

	virtual void DeleteContact(HWND owner, const std::string &uid)
	{
		if (!configured)
		{
			MessageBoxA(owner, "Set the address book first (Settings / Plugins / CardDAV).", "CardDAV", MB_ICONINFORMATION);
			return;
		}
		VCardContact contact;
		if (uid.empty() || !index.Get(uid, contact))
		{
			MessageBoxA(owner, "This contact is no longer in the list. Sync now and try again.", "CardDAV", MB_ICONWARNING);
			return;
		}
		const int wlen = MultiByteToWideChar(CP_UTF8, 0, contact.name.c_str(), -1, NULL, 0);
		std::wstring wname(wlen > 0 ? wlen : 1, L'\0');
		if (wlen > 0)
			MultiByteToWideChar(CP_UTF8, 0, contact.name.c_str(), -1, &wname[0], wlen);
		const std::wstring question = L"Delete contact \"" + wname +
			L"\" from the address book on the server? This cannot be undone.";
		if (MessageBoxW(owner, question.c_str(), L"CardDAV", MB_YESNO | MB_ICONQUESTION) != IDYES)
			return;
		const Config cfg = config;
		const std::string error = Busy::Run(owner, [&]() {
			std::string e;
			return ::DeleteContact(cfg, contact, e) ? std::string() : e;
		});
		const bool ok = error.empty();
		if (ok)
			HostLog("contact deleted");
		else
		{
			HostLog("delete contact failed: %s", error.c_str());
			MessageBoxA(owner, error.c_str(), "CardDAV", MB_ICONERROR);
		}
		sync.SyncNow();
	}

	virtual void EditContact(HWND owner, const std::string &uid)
	{
		if (!configured)
		{
			MessageBoxA(owner, "Set the address book first (Settings / Plugins / CardDAV).", "CardDAV", MB_ICONINFORMATION);
			return;
		}
		VCardContact contact;
		if (uid.empty() || !index.Get(uid, contact))
		{
			MessageBoxA(owner, "This contact is no longer in the list. Sync now and try again.", "CardDAV", MB_ICONWARNING);
			return;
		}
		const VCardContact orig = contact;
		ContactDialog::Show(owner, contact, false, [this, orig](const VCardContact &edited) {
			return SaveToServer(orig, edited, false);
		});
	}

	virtual void SyncNow(void)
	{
		if (!configured)
			return;
		HostLog("sync requested from the page");
		sync.SyncNow();
	}

	virtual unsigned int Revision(void)
	{
		return index.Revision();
	}

	virtual std::string StatusText(void)
	{
		if (!configured)
			return "Address book not configured - open plugin settings (Settings / Plugins).";
		char buf[64];
		snprintf(buf, sizeof(buf), "Type name, company or number to search (%u contacts).", index.Size());
		return std::string(buf) + " " + sync.StatusText();
	}

private:
	enum { MAX_ROWS = 200 };

	void RemovePage(void)
	{
		if (pageId <= 0)
			return;
		Json::Value params(Json::objectValue), result;
		params["pageId"] = pageId;
		HostInvoke("RemoveMainPage", params, result);
		pageId = 0;
	}

	bool started;
	bool configured;
	Config config;
	std::string configPath;
	ContactIndex index;
	AddressBookSync sync;
	Page page;
	int pageId;
};

Plugin plugin;

const char* TSIP_V2_CALL GetMetadata(void)
{
	// name provider: tSIP sends "resolve_name" for incoming / outgoing calls
	return "{\"name\":\"CardDAV\",\"version\":\"0.1\","
		"\"description\":\"CardDAV address book: CardDAV page (search, call, message), caller names (priority 50: below phonebook, above SIP display name)\","
		"\"capabilities\":{\"nameProvider\":{\"priority\":50}}}";
}

int TSIP_V2_CALL Start(void)
{
	return plugin.Start();
}

int TSIP_V2_CALL Stop(void)
{
	return plugin.Stop();
}

void TSIP_V2_CALL Shutdown(void)
{
	plugin.Stop();		// no thread may outlive the host
	host = NULL;
}

void TSIP_V2_CALL OnEvent(const char *type, const char *json)
{
	if (type && strcmp(type, "resolve_name") == 0)
		plugin.OnResolveName(json);
}

void TSIP_V2_CALL ShowSettings(void *parentHwnd)
{
	plugin.ShowSettings(static_cast<HWND>(parentHwnd));
}

}	// namespace


void HostLog(const char *fmt, ...)
{
	const struct TSIP_HOST_API *h = host;
	if (!h || !TSIP_HOST_HAS(h, Log) || !h->Log)
		return;
	char buf[2048] = "CardDAV: ";
	const size_t prefix = strlen(buf);
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf + prefix, sizeof(buf) - prefix - 2, fmt, ap);
	va_end(ap);
	buf[sizeof(buf) - 2] = '\0';
	strcat(buf, "\n");
	h->Log(h->cookie, buf);
}

int HostInvoke(const char *method, const Json::Value &params, Json::Value &result)
{
	const struct TSIP_HOST_API *h = host;
	if (!h || !TSIP_HOST_HAS(h, Invoke) || !h->Invoke)
		return TSIP_ERR_NOT_AVAILABLE;

	Json::FastWriter writer;
	std::string jsonParams = writer.write(params);
	if (!jsonParams.empty() && jsonParams[jsonParams.size() - 1] == '\n')
		jsonParams.erase(jsonParams.size() - 1);
	char *jsonResult = NULL;
	int status = h->Invoke(h->cookie, method, jsonParams.c_str(), &jsonResult);
	result = Json::Value(Json::objectValue);
	if (jsonResult)
	{
		Json::Reader reader;
		reader.parse(jsonResult, result);
		if (TSIP_HOST_HAS(h, Free) && h->Free)
			h->Free(h->cookie, jsonResult);
	}
	return status;
}

extern "C" __declspec(dllexport) int TSIP_V2_CALL tSipPluginInit(const struct TSIP_HOST_API *hostApi, struct TSIP_PLUGIN_API *pluginApi)
{
	if (hostApi == NULL || pluginApi == NULL)
		return -1;
	if (!TSIP_HOST_HAS(hostApi, Log) || !TSIP_HOST_HAS(hostApi, Invoke) || !TSIP_HOST_HAS(hostApi, Free))
		return -2;
	host = hostApi;

	if (TSIP_PLUGIN_HAS(pluginApi, GetMetadata))
		pluginApi->GetMetadata = GetMetadata;
	if (TSIP_PLUGIN_HAS(pluginApi, Start))
		pluginApi->Start = Start;
	if (TSIP_PLUGIN_HAS(pluginApi, Stop))
		pluginApi->Stop = Stop;
	if (TSIP_PLUGIN_HAS(pluginApi, Shutdown))
		pluginApi->Shutdown = Shutdown;
	if (TSIP_PLUGIN_HAS(pluginApi, OnEvent))
		pluginApi->OnEvent = OnEvent;
	if (TSIP_PLUGIN_HAS(pluginApi, ShowSettings))
		pluginApi->ShowSettings = ShowSettings;
	return 0;
}
