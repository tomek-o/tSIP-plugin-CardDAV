#include "SettingsDialog.h"
#include "CardDav.h"
#include "Busy.h"
#include "DialogTemplate.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{

enum
{
	IDC_URL = 1002,
	IDC_USERNAME,
	IDC_PASSWORD,
	IDC_SYNC_INTERVAL,
	IDC_TIMEOUT,
	IDC_TEST,
	IDC_SYNC_NOW,
	IDC_TEST_RESULT
};

/** \brief Sync interval choices (minutes) */
struct IntervalChoice
{
	unsigned int minutes;
	const wchar_t *label;
};
const IntervalChoice INTERVALS[] = {
	{ 5, L"5 minutes" },
	{ 15, L"15 minutes" },
	{ 30, L"30 minutes" },
	{ 60, L"1 hour" },
	{ 120, L"2 hours" },
	{ 240, L"4 hours" },
	{ 1440, L"1 day" }
};

const wchar_t *const TITLE = L"CardDAV plugin settings";

struct Context
{
	Config *cfg;
	std::function<void()> syncNow;
};

void SetNumber(HWND dlg, int id, unsigned long value)
{
	char buf[32];
	snprintf(buf, sizeof(buf), "%lu", value);
	SetDlgItemTextW(dlg, id, ToWide(buf).c_str());
}

/** \return false if text is not a number in range (empty: emptyValue) */
bool GetNumber(HWND dlg, int id, long minValue, long maxValue, long emptyValue, long &value)
{
	const std::string text = Trim(GetTextUtf8(dlg, id));
	if (text.empty())
	{
		value = emptyValue;
		return true;
	}
	char *end = NULL;
	value = strtol(text.c_str(), &end, 10);
	return *end == '\0' && value >= minValue && value <= maxValue;
}

/** \brief Fill the interval dropdown; item data = minutes */
void FillIntervals(HWND dlg)
{
	for (size_t i = 0; i < sizeof(INTERVALS) / sizeof(INTERVALS[0]); i++)
	{
		const int idx = static_cast<int>(SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_ADDSTRING, 0,
			reinterpret_cast<LPARAM>(INTERVALS[i].label)));
		SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_SETITEMDATA, idx, INTERVALS[i].minutes);
	}
}

/** \brief Select the item with these minutes; a value not in the list is added (so a saved value is kept) */
void SelectInterval(HWND dlg, unsigned int minutes)
{
	const int count = static_cast<int>(SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_GETCOUNT, 0, 0));
	for (int i = 0; i < count; i++)
	{
		if (static_cast<unsigned int>(SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_GETITEMDATA, i, 0)) == minutes)
		{
			SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_SETCURSEL, i, 0);
			return;
		}
	}
	char buf[64];
	snprintf(buf, sizeof(buf), "%u minutes", minutes);
	const int idx = static_cast<int>(SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_ADDSTRING, 0,
		reinterpret_cast<LPARAM>(ToWide(buf).c_str())));
	SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_SETITEMDATA, idx, minutes);
	SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_SETCURSEL, idx, 0);
}

unsigned int SelectedInterval(HWND dlg)
{
	const int sel = static_cast<int>(SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_GETCURSEL, 0, 0));
	if (sel < 0)
		return 60;
	return static_cast<unsigned int>(SendDlgItemMessageW(dlg, IDC_SYNC_INTERVAL, CB_GETITEMDATA, sel, 0));
}

/** \brief Center the dialog on the work area of the screen (the owner position was not reliable) */
void CenterOnScreen(HWND dlg)
{
	RECT d;
	GetWindowRect(dlg, &d);
	const int dw = d.right - d.left, dh = d.bottom - d.top;
	MONITORINFO mi;
	ZeroMemory(&mi, sizeof(mi));
	mi.cbSize = sizeof(mi);
	HMONITOR mon = MonitorFromWindow(dlg, MONITOR_DEFAULTTOPRIMARY);
	if (!GetMonitorInfo(mon, &mi))
		return;
	const RECT &w = mi.rcWork;
	const int x = w.left + (w.right - w.left - dw) / 2;
	const int y = w.top + (w.bottom - w.top - dh) / 2;
	SetWindowPos(dlg, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

void WriteFields(HWND dlg, const Config &c)
{
	SetDlgItemTextW(dlg, IDC_URL, ToWide(c.url).c_str());
	SetDlgItemTextW(dlg, IDC_USERNAME, ToWide(c.username).c_str());
	SetDlgItemTextW(dlg, IDC_PASSWORD, ToWide(c.password).c_str());
	SelectInterval(dlg, c.syncIntervalMin);
	SetNumber(dlg, IDC_TIMEOUT, c.timeoutSec);
}

/** \param validate show message and return false on invalid values */
bool ReadFields(HWND dlg, Config &c, bool validate)
{
	const std::string url = Trim(GetTextUtf8(dlg, IDC_URL));
	if (validate && url.empty())
	{
		MessageBoxW(dlg, L"Address book URL: enter the URL of the address book collection.", TITLE, MB_ICONWARNING);
		return false;
	}
	if (validate && url.compare(0, 7, "http://") != 0 && url.compare(0, 8, "https://") != 0)
	{
		MessageBoxW(dlg, L"Address book URL has to start with https:// (or http://).", TITLE, MB_ICONWARNING);
		return false;
	}
	long interval = 60, timeout = 20;
	interval = static_cast<long>(SelectedInterval(dlg));
	if (!GetNumber(dlg, IDC_TIMEOUT, 1, 120, 20, timeout) && validate)
	{
		MessageBoxW(dlg, L"Timeout: enter a number of seconds 1..120.", TITLE, MB_ICONWARNING);
		return false;
	}
	c.url = url;
	c.username = Trim(GetTextUtf8(dlg, IDC_USERNAME));
	c.password = GetTextUtf8(dlg, IDC_PASSWORD);
	c.syncIntervalMin = static_cast<unsigned int>(interval);
	c.timeoutSec = static_cast<unsigned int>(timeout);
	return true;
}

/** Fetch the address book with the values from the dialog and report what came back */
void TestConnection(HWND dlg)
{
	Config c;
	if (!ReadFields(dlg, c, true))
		return;
	SetDlgItemTextW(dlg, IDC_TEST_RESULT, L"Testing...");
	UpdateWindow(GetDlgItem(dlg, IDC_TEST_RESULT));

	// on a thread: the window stays responsive (and repaints) while the server answers or times out
	std::vector<VCardContact> contacts;
	std::string error;
	std::string text;
	const bool fetched = Busy::Run(dlg, [&]() {
		return FetchAddressBook(c, contacts, error) ? std::string() : std::string("failed");
	}).empty();
	if (!fetched)
	{
		text = "Failed: " + error;
	}
	else
	{
		char buf[128];
		snprintf(buf, sizeof(buf), "Connected. %u contact(s).",
			static_cast<unsigned int>(contacts.size()));
		text = buf;
		if (contacts.empty())
			text += " Empty address book, or not an address book collection?";
	}
	SetDlgItemTextW(dlg, IDC_TEST_RESULT, ToWide(text).c_str());
}

INT_PTR CALLBACK DlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG: {
		Context *ctx = reinterpret_cast<Context*>(lParam);
		SetWindowLongPtr(dlg, GWLP_USERDATA, lParam);
		CenterOnScreen(dlg);
		FillIntervals(dlg);
		WriteFields(dlg, *ctx->cfg);
		return TRUE;
	}
	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_TEST:
			TestConnection(dlg);
			return TRUE;
		case IDC_SYNC_NOW: {
			Context *ctx = reinterpret_cast<Context*>(GetWindowLongPtr(dlg, GWLP_USERDATA));
			if (ctx->syncNow)
				ctx->syncNow();
			SetDlgItemTextW(dlg, IDC_TEST_RESULT, L"Sync requested (only if the plugin is running; save and restart to apply other changes).");
			return TRUE;
		}
		case IDOK: {
			Context *ctx = reinterpret_cast<Context*>(GetWindowLongPtr(dlg, GWLP_USERDATA));
			Config c = *ctx->cfg;
			if (!ReadFields(dlg, c, true))
				return TRUE;
			*ctx->cfg = c;
			EndDialog(dlg, IDOK);
			return TRUE;
		}
		case IDCANCEL:
			EndDialog(dlg, IDCANCEL);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

}	// namespace

bool SettingsDialog::Show(HWND parent, Config &cfg, std::function<void()> syncNow)
{
	const short L = 8, X = 90, W = 262;
	DialogTemplate t(TITLE, 360, 156);

	t.AddLabel(L, 10, 80, L"Address book URL:");
	t.AddEdit(X, 10, W, IDC_URL);
	t.AddItem(CLS_STATIC, SS_LEFT, X, 21, W, 10, 0xFFFF,
		L"Collection URL, not the server root. HTTPS recommended.");
	t.AddLabel(L, 36, 80, L"Username:");
	t.AddEdit(X, 36, 160, IDC_USERNAME);
	t.AddLabel(L, 51, 80, L"Password:");
	t.AddEdit(X, 51, 160, IDC_PASSWORD, ES_PASSWORD);
	t.AddLabel(L, 66, 80, L"Sync every:");
	t.AddItem(CLS_COMBOBOX, CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, X, 66, 90, 80, IDC_SYNC_INTERVAL, L"");
	t.AddLabel(L, 81, 80, L"Timeout [s]:");
	t.AddEdit(X, 81, 40, IDC_TIMEOUT, ES_NUMBER);

	t.AddItem(CLS_BUTTON, BS_PUSHBUTTON | WS_TABSTOP, L, 100, 70, 14, IDC_TEST, L"Test connection");
	t.AddItem(CLS_BUTTON, BS_PUSHBUTTON | WS_TABSTOP, L + 76, 100, 70, 14, IDC_SYNC_NOW, L"Sync now");
	t.AddItem(CLS_STATIC, SS_LEFT | SS_NOPREFIX, L, 118, 344, 12, IDC_TEST_RESULT, L"");

	t.AddItem(CLS_BUTTON, BS_DEFPUSHBUTTON | WS_TABSTOP, 248, 136, 50, 14, IDOK, L"OK");
	t.AddItem(CLS_BUTTON, BS_PUSHBUTTON | WS_TABSTOP, 302, 136, 50, 14, IDCANCEL, L"Cancel");

	Context ctx;
	ctx.cfg = &cfg;
	ctx.syncNow = syncNow;
	return DialogBoxIndirectParamW(GetModuleHandleW(NULL), t.Get(), parent, DlgProc, reinterpret_cast<LPARAM>(&ctx)) == IDOK;
}
