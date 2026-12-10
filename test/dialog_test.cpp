// Drives the modal settings dialog from a helper thread under Wine: fills the fields, runs
// "Test connection", then presses OK, and checks the returned Config.
#include "SettingsDialog.h"

#include <windows.h>
#include <cstdio>
#include <string>

static int failures = 0;
static void Check(bool ok, const char *what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		failures++;
}

// control ids as in SettingsDialog.cpp
enum { ID_URL = 1002, ID_USERNAME = 1003, ID_PASSWORD = 1004, ID_SYNC_INTERVAL = 1005, ID_TIMEOUT = 1006,
	ID_TEST = 1007, ID_SYNC_NOW = 1008, ID_TEST_RESULT = 1009 };

static HWND g_dlg = NULL;
static std::string g_result;
static int g_syncCalls = 0;

static DWORD WINAPI Driver(LPVOID)
{
	for (int i = 0; i < 100 && !g_dlg; i++)
	{
		g_dlg = FindWindowW(L"#32770", L"CardDAV plugin settings");
		Sleep(100);
	}
	if (!g_dlg)
		return 1;
	Sleep(300);
	{
		wchar_t init[32] = L"";
		int sel = (int)SendDlgItemMessageW(g_dlg, ID_SYNC_INTERVAL, CB_GETCURSEL, 0, 0);
		Check(SendDlgItemMessageW(g_dlg, ID_SYNC_INTERVAL, CB_GETITEMDATA, sel, 0) == 60, "interval dropdown starts with saved 60 minutes");
	}
	SetDlgItemTextW(g_dlg, ID_URL, L"http://127.0.0.1:5232/tomek/contacts/");
	SetDlgItemTextW(g_dlg, ID_USERNAME, L"tomek");
	SetDlgItemTextW(g_dlg, ID_PASSWORD, L"wrong");
	SendMessageW(g_dlg, WM_COMMAND, MAKEWPARAM(ID_TEST, BN_CLICKED), 0);
	wchar_t buf[256] = L"";
	GetDlgItemTextW(g_dlg, ID_TEST_RESULT, buf, 256);
	char a[256];
	WideCharToMultiByte(CP_UTF8, 0, buf, -1, a, sizeof(a), NULL, NULL);
	g_result = std::string("wrong password: ") + a;
	// now the right password, test again
	SetDlgItemTextW(g_dlg, ID_PASSWORD, L"test123");
	SendMessageW(g_dlg, WM_COMMAND, MAKEWPARAM(ID_TEST, BN_CLICKED), 0);
	GetDlgItemTextW(g_dlg, ID_TEST_RESULT, buf, 256);
	WideCharToMultiByte(CP_UTF8, 0, buf, -1, a, sizeof(a), NULL, NULL);
	g_result += std::string("\nright password: ") + a;
	SendDlgItemMessageW(g_dlg, ID_SYNC_INTERVAL, CB_SETCURSEL, 1, 0);	// item 1 = 15 minutes
	SetDlgItemTextW(g_dlg, ID_TIMEOUT, L"7");
	SendMessageW(g_dlg, WM_COMMAND, MAKEWPARAM(ID_SYNC_NOW, BN_CLICKED), 0);
	SendMessageW(g_dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
	return 0;
}

int main(void)
{
	Config cfg;
	cfg.url = "";
	cfg.syncIntervalMin = 60;
	cfg.timeoutSec = 20;
	HANDLE t = CreateThread(NULL, 0, Driver, NULL, 0, NULL);
	const bool ok = SettingsDialog::Show(NULL, cfg, []() { g_syncCalls++; });
	WaitForSingleObject(t, 20000);
	CloseHandle(t);
	printf("%s\n", g_result.c_str());
	Check(ok, "OK returned true");
	Check(cfg.url == "http://127.0.0.1:5232/tomek/contacts/", "url returned");
	Check(cfg.username == "tomek" && cfg.password == "test123", "username and password returned");
	Check(cfg.syncIntervalMin == 15 && cfg.timeoutSec == 7, "interval and timeout returned");
	Check(g_result.find("Connected") != std::string::npos, "right password: Connected");
	Check(g_result.find("wrong password: Failed") != std::string::npos, "wrong password: Failed reported");
	printf("\n%s (%d failure(s))\n", failures ? "FAILED" : "ALL PASSED", failures);
	return failures ? 1 : 0;
}
