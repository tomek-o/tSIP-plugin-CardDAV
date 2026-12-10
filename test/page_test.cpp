// GUI test of the CardDAV page under Wine: creates the page in a parent window, types search text
// (EN_CHANGE), checks rows (one per contact), columns and status, Enter in the edit box and in the list,
// then destroys everything.
#include "Index.h"
#include "Page.h"

#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <string>
#include <vector>

#include <cstdarg>
#include "json/json.h"
void HostLog(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	printf("\n");
	va_end(ap);
}

int HostInvoke(const char *, const Json::Value &, Json::Value &)
{
	return -1;
}

static int failures = 0;

static void Check(bool ok, const char *what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		failures++;
}

class FakeActions: public Page::Actions
{
public:
	ContactIndex index;
	int calls, messages, syncs;
	std::string lastCallName, lastCallNumber;
	FakeActions(void): calls(0), messages(0), syncs(0) {}
	virtual void Search(const std::string &text, std::vector<ContactRow> &rows, std::string &status)
	{
		index.Search(text, 200, rows);
		char buf[64];
		snprintf(buf, sizeof(buf), "%u contact(s).", static_cast<unsigned int>(rows.size()));
		status = buf;
	}
	virtual void Call(const std::string &name, const std::string &number)
	{
		calls++;
		lastCallName = name;
		lastCallNumber = number;
	}
	virtual void Message(const std::string &, const std::string &) { messages++; }
	virtual void SyncNow(void) { syncs++; }
	virtual std::string StatusText(void) { return "IDLE"; }
	virtual unsigned int Revision(void) { return index.Revision(); }
	int adds = 0, edits = 0;
	virtual void AddContact(HWND) { adds++; }
	virtual void EditContact(HWND, const std::string &) { edits++; }
	int deletes = 0;
	virtual void DeleteContact(HWND, const std::string &) { deletes++; }
};

static std::wstring GetText(HWND hwnd)
{
	int len = GetWindowTextLengthW(hwnd);
	std::wstring w(len + 1, L'\0');
	GetWindowTextW(hwnd, &w[0], len + 1);
	w.resize(len);
	return w;
}

static std::wstring ListItemText(HWND list, int row, int col)
{
	wchar_t buf[256] = L"";
	LVITEMW item;
	memset(&item, 0, sizeof(item));
	item.iSubItem = col;
	item.pszText = buf;
	item.cchTextMax = 256;
	SendMessageW(list, LVM_GETITEMTEXTW, row, reinterpret_cast<LPARAM>(&item));
	return buf;
}

static void Type(HWND page, HWND edit, const wchar_t *text)
{
	SetWindowTextW(edit, text);
	SendMessageW(page, WM_COMMAND, MAKEWPARAM(101, EN_CHANGE), reinterpret_cast<LPARAM>(edit));
}

static int Rows(HWND list)
{
	return static_cast<int>(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0));
}

int main(void)
{
	FakeActions actions;
	std::vector<VCardContact> contacts;
	VCardContact a;
	a.name = "Anna Müller";
	a.company = "Müller GmbH";
	a.phones.push_back("+48 22 123-45-67");
	a.phones.push_back("0221234567");
	VCardContact j;
	j.name = "Jörg Smith";
	j.phones.push_back("+1-555-0100");
	contacts.push_back(a);
	contacts.push_back(j);
	actions.index.Replace(contacts);

	HWND parent = CreateWindowExW(0, L"STATIC", L"CardDAV page test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
		100, 100, 420, 320, NULL, NULL, GetModuleHandleW(NULL), NULL);
	Check(parent != NULL, "parent window created");

	Page page;
	Check(page.Create(parent, 400, 280, &actions), "page created");
	HWND pw = page.GetHandle();
	HWND edit = GetDlgItem(pw, 101);
	HWND status = GetDlgItem(pw, 102);
	HWND list = GetDlgItem(pw, 103);
	Check(edit && list && status, "edit, status and list controls exist");
	Check(Rows(list) >= 2, "list filled at creation with empty filter (whole address book)");

	Type(pw, edit, L"anna");
	Check(Rows(list) == 1, "search 'anna': one row per contact (1 row, not 2)");
	Check(ListItemText(list, 0, 0) == L"Anna Müller", "row name");
	Check(ListItemText(list, 0, 1) == L"+48 22 123-45-67, 0221234567", "row lists all numbers");
	Check(ListItemText(list, 0, 2) == L"Müller GmbH", "row company column");
	printf("  status: '%ls'\n", GetText(status).c_str());

	Type(pw, edit, L"0221");
	Check(Rows(list) == 1, "search '0221': 1 row");

	Type(pw, edit, L"MÜLLER");
	Check(Rows(list) == 1, "search 'MÜLLER' (Unicode case-insensitive): 1 row");

	Type(pw, edit, L"nobody");
	Check(Rows(list) == 0, "search 'nobody': no rows");
	Check(GetText(status) == L"0 contact(s).", "status after no match");

	Type(pw, edit, L"");
	Check(Rows(list) >= 2, "empty text: whole address book listed (one row per contact)");
	Check(GetText(status).find(L"contact") != std::wstring::npos, "empty text: status shows contact count");

	// Enter in the list calls the first number of the selected contact
	Type(pw, edit, L"smith");
	Check(Rows(list) == 1, "search 'smith': 1 row");
	ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
	NMLVKEYDOWN kd;
	memset(&kd, 0, sizeof(kd));
	kd.hdr.hwndFrom = list;
	kd.hdr.idFrom = 103;
	kd.hdr.code = LVN_KEYDOWN;
	kd.wVKey = VK_RETURN;
	SendMessageW(pw, WM_NOTIFY, 103, reinterpret_cast<LPARAM>(&kd));
	Check(actions.calls == 1 && actions.lastCallNumber == "+1-555-0100" && actions.lastCallName == "Jörg Smith",
		"Enter in list calls the contact's number with its name");

	// Enter in the edit box moves focus to the list (no call)
	Type(pw, edit, L"anna");
	SetFocus(edit);
	SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
	Check(GetFocus() == list, "Enter in edit moves focus to list");
	Check(actions.calls == 1, "Enter in edit does not call");

	// no hotkey for sync: F5 in the edit box and in the list does not start one
	SendMessageW(edit, WM_KEYDOWN, VK_F5, 0);
	Check(actions.syncs == 0, "F5 in edit does not sync (no hotkey)");

	// F5 in the list does not start a sync either
	NMLVKEYDOWN kf5;
	memset(&kf5, 0, sizeof(kf5));
	kf5.hdr.hwndFrom = list;
	kf5.hdr.idFrom = 103;
	kf5.hdr.code = LVN_KEYDOWN;
	kf5.wVKey = VK_F5;
	SendMessageW(pw, WM_NOTIFY, 103, reinterpret_cast<LPARAM>(&kf5));
	Check(actions.syncs == 0, "F5 in list does not sync (no hotkey)");

	DestroyWindow(parent);
	page.Destroy();
	printf("\n%s (%d failure(s))\n", failures ? "FAILED" : "ALL PASSED", failures);
	return failures ? 1 : 0;
}
