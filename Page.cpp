#include "Page.h"

#include "resource.h"

#include <commctrl.h>
#include <cstdio>
#include <cstring>

namespace
{

const wchar_t *const CLASS_NAME = L"TsipCardDavPage";

enum
{
	ID_EDIT = 101,
	ID_STATUS,
	ID_LIST
};

enum
{
	TIMER_STATUS = 1,
	STATUS_PERIOD_MS = 500		// sync state and index revision are checked this often (a quick sync must still show "Syncing...")
};

// context menu: per-number commands (index added to the base), then single items
enum
{
	CMD_CALL = 1000,
	CMD_MESSAGE = 2000,
	CMD_COPY = 3000,
	CMD_COPY_NAME = 4000,
	CMD_SYNC = 4001,
	CMD_EDIT = 4002,
	CMD_NEW = 4003,
	CMD_DELETE = 4004,
	CMD_MAX_NUMBERS = 100
};

const int MARGIN = 4;
const int EDIT_HEIGHT = 22;
const int ICON_SIZE = 16;
const int ICON_GAP = 6;		///< icon to the left of the search box
const int EDIT_LEFT = MARGIN + ICON_SIZE + ICON_GAP;
const int STATUS_HEIGHT = 18;

std::wstring ToWide(const std::string &utf8)
{
	if (utf8.empty())
		return std::wstring();
	int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, NULL, 0);
	if (len <= 0)
		return std::wstring();
	std::wstring w(len, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &w[0], len);
	w.resize(len - 1);
	return w;
}

std::string ToUtf8(const std::wstring &w)
{
	if (w.empty())
		return std::string();
	int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
	if (len <= 1)
		return std::string();
	std::string s(len, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], len, NULL, NULL);
	s.resize(len - 1);
	return s;
}

std::string Trim(const std::string &s)
{
	size_t b = s.find_first_not_of(" \t");
	if (b == std::string::npos)
		return std::string();
	size_t e = s.find_last_not_of(" \t");
	return s.substr(b, e - b + 1);
}

std::string JoinNumbers(const std::vector<std::string> &numbers)
{
	std::string s;
	for (size_t i = 0; i < numbers.size(); i++)
	{
		if (i)
			s += ", ";
		s += numbers[i];
	}
	return s;
}

HINSTANCE ModuleInstance(void)
{
	HINSTANCE self = NULL;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&ModuleInstance), &self);
	return self;
}

bool classRegistered = false;

}	// namespace

Page::Page(void): wnd(NULL), edit(NULL), icon(NULL), status(NULL), list(NULL), font(NULL), editOrigProc(NULL), actions(NULL), revision(0)
{}

Page::~Page()
{
	Destroy();
}

bool Page::Create(HWND parent, int width, int height, Actions *a)
{
	actions = a;
	shown.clear();
	revision = a ? a->Revision() : 0;
	lastSync = a ? a->StatusText() : std::string();

	INITCOMMONCONTROLSEX icc;
	icc.dwSize = sizeof(icc);
	icc.dwICC = ICC_LISTVIEW_CLASSES;
	InitCommonControlsEx(&icc);

	const HINSTANCE self = ModuleInstance();
	if (!classRegistered)
	{
		WNDCLASSEXW wc;
		memset(&wc, 0, sizeof(wc));
		wc.cbSize = sizeof(wc);
		wc.lpfnWndProc = WndProc;
		wc.hInstance = self;
		wc.hCursor = LoadCursor(NULL, IDC_ARROW);
		wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
		wc.lpszClassName = CLASS_NAME;
		if (!RegisterClassExW(&wc))
			return false;
		classRegistered = true;
	}

	wnd = CreateWindowExW(0, CLASS_NAME, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
		0, 0, width, height, parent, NULL, self, this);
	if (!wnd)
		return false;
	RunSearch();		// fill the list with the current address book (empty filter = all contacts)
	return true;
}

void Page::Destroy(void)
{
	if (wnd)
	{
		DestroyWindow(wnd);
		wnd = NULL;
	}
	if (classRegistered)
	{
		UnregisterClassW(CLASS_NAME, ModuleInstance());
		classRegistered = false;
	}
	actions = NULL;
}

LRESULT CALLBACK Page::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	Page *self = reinterpret_cast<Page*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
	if (msg == WM_NCCREATE)
	{
		CREATESTRUCT *cs = reinterpret_cast<CREATESTRUCT*>(lParam);
		self = static_cast<Page*>(cs->lpCreateParams);
		SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
		self->wnd = hwnd;
	}
	if (!self)
		return DefWindowProc(hwnd, msg, wParam, lParam);
	LRESULT r = self->OnMessage(msg, wParam, lParam);
	if (msg == WM_NCDESTROY)
	{
		SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
		self->wnd = NULL;
	}
	return r;
}

/** Edit subclass: Enter / Down = go to the list (first row selected) */
LRESULT CALLBACK Page::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	Page *self = reinterpret_cast<Page*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
	if (self == NULL)
		return DefWindowProcW(hwnd, msg, wParam, lParam);
	WNDPROC orig = self->editOrigProc;
	if (msg == WM_KEYDOWN && (wParam == VK_RETURN || wParam == VK_DOWN) && !self->shown.empty())
	{
		SetFocus(self->list);
		if (self->SelectedIndex() < 0)
			ListView_SetItemState(self->list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
		return 0;
	}
	if (msg == WM_CHAR && (wParam == '\r' || wParam == '\n'))
		return 0;	// no beep
	if (msg == WM_NCDESTROY)
	{
		SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
		SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
	}
	return CallWindowProcW(orig, hwnd, msg, wParam, lParam);
}

LRESULT Page::OnMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_CREATE: {
		HINSTANCE inst = reinterpret_cast<CREATESTRUCT*>(lParam)->hInstance;
		font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
		edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
			0, 0, 10, 10, wnd, reinterpret_cast<HMENU>(ID_EDIT), inst, NULL);
		SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search: name, company or number"));
		icon = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_BITMAP | SS_CENTERIMAGE,
			0, 0, ICON_SIZE, ICON_SIZE, wnd, NULL, inst, NULL);
		SetSearchIcon(icon, inst);
		SetWindowLongPtr(edit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
		editOrigProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EditProc)));
		status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX,
			0, 0, 10, 10, wnd, reinterpret_cast<HMENU>(ID_STATUS), inst, NULL);
		list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
			0, 0, 10, 10, wnd, reinterpret_cast<HMENU>(ID_LIST), inst, NULL);
		ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
		static const struct { const wchar_t *title; int width; } columns[] = {
			{ L"Name", 150 }, { L"Numbers", 150 }, { L"Company", 110 }
		};
		for (int i = 0; i < 3; i++)
		{
			LVCOLUMNW col;
			memset(&col, 0, sizeof(col));
			col.mask = LVCF_TEXT | LVCF_WIDTH;
			col.pszText = const_cast<wchar_t*>(columns[i].title);
			col.cx = columns[i].width;
			SendMessageW(list, LVM_INSERTCOLUMNW, i, reinterpret_cast<LPARAM>(&col));
		}
		SendMessage(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
		SendMessage(status, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
		SendMessage(list, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
		if (actions)
			SetStatus(actions->StatusText());
		SetTimer(wnd, TIMER_STATUS, STATUS_PERIOD_MS, NULL);
		return 0;
	}
	case WM_SIZE:
		Layout(LOWORD(lParam), HIWORD(lParam));
		return 0;
	case WM_SHOWWINDOW:
		if (wParam && edit)
		{
			RunSearch();	// a sync may have finished while the tab was hidden
			SetFocus(edit);
		}
		break;
	case WM_COMMAND:
		if (LOWORD(wParam) == ID_EDIT && HIWORD(wParam) == EN_CHANGE)
		{
			RunSearch();
			return 0;
		}
		break;
	case WM_TIMER:
		if (wParam == TIMER_STATUS && actions && edit)
		{
			// index replaced by a sync, or the sync state changed (Syncing... / failed): search again
			const unsigned int rev = actions->Revision();
			const std::string sync = actions->StatusText();
			if (rev != revision || sync != lastSync)
			{
				revision = rev;
				lastSync = sync;
				RunSearch();
			}
		}
		return 0;
	case WM_CONTEXTMENU:
		if (reinterpret_cast<HWND>(wParam) == list)
		{
			int x = static_cast<short>(LOWORD(lParam));
			int y = static_cast<short>(HIWORD(lParam));
			if (x == -1 && y == -1)
			{
				RECT rc;
				int sel = SelectedIndex();
				POINT pt = { 0, 0 };
				if (sel >= 0 && ListView_GetItemRect(list, sel, &rc, LVIR_BOUNDS))
				{
					pt.x = rc.left + 20;
					pt.y = rc.bottom;
				}
				ClientToScreen(list, &pt);
				x = pt.x;
				y = pt.y;
			}
			else
			{
				LVHITTESTINFO hit;
				memset(&hit, 0, sizeof(hit));
				hit.pt.x = x;
				hit.pt.y = y;
				ScreenToClient(list, &hit.pt);
				int i = ListView_HitTest(list, &hit);
				if (i >= 0)
					ListView_SetItemState(list, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
			}
			ShowContextMenu(x, y);
			return 0;
		}
		break;
	case WM_NOTIFY: {
		NMHDR *nm = reinterpret_cast<NMHDR*>(lParam);
		if (nm->idFrom == ID_LIST)
		{
			if (nm->code == NM_DBLCLK)
				OnCallFirst();
			else if (nm->code == LVN_KEYDOWN)
			{
				const WORD key = reinterpret_cast<NMLVKEYDOWN*>(lParam)->wVKey;
				if (key == VK_RETURN)
					OnCallFirst();
			}
			else if (nm->code == LVN_GETINFOTIPW)
			{
				OnTooltip(reinterpret_cast<NMLVGETINFOTIPW*>(lParam));
			}
		}
		return 0;
	}
	case WM_DESTROY:
		KillTimer(wnd, TIMER_STATUS);
		break;
	}
	return DefWindowProc(wnd, msg, wParam, lParam);
}

/** \brief Icon from the resource with its magenta background replaced by the window colour
	(the same bitmap as tSIP Contacts uses for its filter) */
void Page::SetSearchIcon(HWND target, HINSTANCE inst)
{
	HBITMAP bmp = static_cast<HBITMAP>(LoadImageW(inst, MAKEINTRESOURCEW(IDB_SEARCH_ICON), IMAGE_BITMAP, 0, 0,
		LR_CREATEDIBSECTION));
	if (!bmp)
		return;
	DIBSECTION ds;
	if (GetObject(bmp, sizeof(ds), &ds) == sizeof(ds) && ds.dsBm.bmBitsPixel == 32 && ds.dsBm.bmBits)
	{
		const COLORREF back = GetSysColor(COLOR_BTNFACE);	// as the page background (COLOR_BTNFACE + 1 brush)
		const BYTE br = GetRValue(back), bg = GetGValue(back), bb = GetBValue(back);
		BYTE *px = static_cast<BYTE*>(ds.dsBm.bmBits);
		const int count = ds.dsBm.bmWidth * abs(ds.dsBm.bmHeight);
		for (int i = 0; i < count; i++, px += 4)
		{
			if (px[0] == 0xFF && px[1] == 0x00 && px[2] == 0xFF)	// BGR magenta: transparent in the bitmap
			{
				px[0] = bb;
				px[1] = bg;
				px[2] = br;
			}
		}
	}
	SendMessageW(target, STM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(bmp));
}

void Page::Layout(int width, int height)
{
	if (!edit)
		return;
	MoveWindow(icon, MARGIN, MARGIN + (EDIT_HEIGHT - ICON_SIZE) / 2, ICON_SIZE, ICON_SIZE, TRUE);
	MoveWindow(edit, EDIT_LEFT, MARGIN, width - EDIT_LEFT - MARGIN, EDIT_HEIGHT, TRUE);
	MoveWindow(status, MARGIN, MARGIN + EDIT_HEIGHT + 3, width - 2 * MARGIN, STATUS_HEIGHT - 3, TRUE);
	const int top = MARGIN + EDIT_HEIGHT + STATUS_HEIGHT;
	MoveWindow(list, 0, top, width, height > top ? height - top : 0, TRUE);
}

void Page::SetStatus(const std::string &text)
{
	if (status)
		SetWindowTextW(status, ToWide(text).c_str());
}

std::string Page::GetSearchText(void)
{
	const int len = GetWindowTextLengthW(edit);
	std::wstring w(len + 1, L'\0');
	GetWindowTextW(edit, &w[0], len + 1);
	w.resize(len);
	return Trim(ToUtf8(w));
}

void Page::RunSearch(void)
{
	if (!actions || !edit)
		return;
	const std::string text = GetSearchText();	// empty text: the whole address book is listed
	std::string st;
	actions->Search(text, shown, st);
	FillList();
	SetStatus(st);
}

int Page::SelectedIndex(void) const
{
	int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
	return (i >= 0 && i < static_cast<int>(shown.size())) ? i : -1;
}

void Page::FillList(void)
{
	if (!list)
		return;
	ListView_DeleteAllItems(list);
	for (size_t i = 0; i < shown.size(); i++)
	{
		const std::wstring name = ToWide(shown[i].name);
		LVITEMW item;
		memset(&item, 0, sizeof(item));
		item.mask = LVIF_TEXT;
		item.iItem = static_cast<int>(i);
		item.pszText = const_cast<wchar_t*>(name.c_str());
		// wide message: ListView_InsertItem is the ANSI macro and would read the struct as bytes
		SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item));
		const std::wstring numbers = shown[i].numbers.empty() ? std::wstring(L"(no number)")
			: ToWide(JoinNumbers(shown[i].numbers));
		const std::wstring company = ToWide(shown[i].company);
		LVITEMW sub;
		memset(&sub, 0, sizeof(sub));
		sub.iSubItem = 1;
		sub.pszText = const_cast<wchar_t*>(numbers.c_str());
		SendMessageW(list, LVM_SETITEMTEXTW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&sub));
		sub.iSubItem = 2;
		sub.pszText = const_cast<wchar_t*>(company.c_str());
		SendMessageW(list, LVM_SETITEMTEXTW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&sub));
	}
}

void Page::OnCallFirst(void)
{
	const int i = SelectedIndex();
	if (i < 0 || !actions || shown[i].numbers.empty())
		return;
	actions->Call(shown[i].name, shown[i].numbers[0]);
}

/** Company, numbers and note of the contact under the mouse (like the tSIP Contacts list) */
void Page::OnTooltip(NMLVGETINFOTIPW *tip)
{
	if (tip->iItem < 0 || tip->iItem >= static_cast<int>(shown.size()) || tip->pszText == NULL || tip->cchTextMax <= 0)
		return;
	const ContactRow &r = shown[tip->iItem];
	std::string text;
	if (!r.company.empty())
		text += "Company: " + r.company + "\n";
	for (size_t i = 0; i < r.numbers.size(); i++)
		text += "Number #" + std::to_string(i + 1) + ": " + r.numbers[i] + "\n";
	if (!r.note.empty())
		text += "Note: " + r.note;
	text = Trim(text);
	const std::wstring w = ToWide(text);
	lstrcpynW(tip->pszText, w.c_str(), tip->cchTextMax);
}

/** Per contact: one number -> "Call <number>" directly; several -> "Call" / "Message" / "Copy" submenus
	with one item per number. Then "Copy name" and "Sync now". */
void Page::ShowContextMenu(int x, int y)
{
	const int sel = SelectedIndex();
	const bool hasRow = sel >= 0;
	const ContactRow row = hasRow ? shown[sel] : ContactRow();
	const size_t count = row.numbers.size() < static_cast<size_t>(CMD_MAX_NUMBERS) ? row.numbers.size() : static_cast<size_t>(CMD_MAX_NUMBERS);

	HMENU menu = CreatePopupMenu();
	if (hasRow && count == 1)
	{
		AppendMenuW(menu, MF_STRING, CMD_CALL, (L"Call " + ToWide(row.numbers[0])).c_str());
		AppendMenuW(menu, MF_STRING, CMD_MESSAGE, (L"Message " + ToWide(row.numbers[0])).c_str());
		AppendMenuW(menu, MF_STRING, CMD_COPY, (L"Copy " + ToWide(row.numbers[0])).c_str());
	}
	else if (hasRow && count > 1)
	{
		HMENU call = CreatePopupMenu(), message = CreatePopupMenu(), copy = CreatePopupMenu();
		for (size_t k = 0; k < count; k++)
		{
			const std::wstring n = ToWide(row.numbers[k]);
			AppendMenuW(call, MF_STRING, CMD_CALL + k, n.c_str());
			AppendMenuW(message, MF_STRING, CMD_MESSAGE + k, n.c_str());
			AppendMenuW(copy, MF_STRING, CMD_COPY + k, n.c_str());
		}
		AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(call), L"Call");
		AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(message), L"Message");
		AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(copy), L"Copy number");
	}
	else if (hasRow)
	{
		AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"(no number)");
	}
	if (hasRow)
	{
		AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
		AppendMenuW(menu, MF_STRING, CMD_COPY_NAME, L"Copy name");
		AppendMenuW(menu, MF_STRING, CMD_EDIT, L"Edit contact...");
		AppendMenuW(menu, MF_STRING, CMD_DELETE, L"Delete contact...");
	}
	AppendMenuW(menu, MF_STRING, CMD_NEW, L"New contact...");
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING, CMD_SYNC, L"Sync now");

	if (GetDlgCtrlID(GetFocus()) == ID_EDIT)
		SetFocus(list);
	const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, wnd, NULL);
	DestroyMenu(menu);	// also destroys the submenus
	if (cmd == 0 || !actions)
		return;

	// the per-number commands are ranges of CMD_* + index
	if (cmd == CMD_COPY_NAME)
	{
		CopyToClipboard(row.name);
	}
	else if (cmd == CMD_EDIT && hasRow)
	{
		actions->EditContact(wnd, row.key);
	}
	else if (cmd == CMD_DELETE && hasRow)
	{
		actions->DeleteContact(wnd, row.key);
	}
	else if (cmd == CMD_NEW)
	{
		actions->AddContact(wnd);
	}
	else if (cmd == CMD_SYNC)
	{
		actions->SyncNow();
	}
	else if (cmd >= CMD_CALL && cmd < CMD_CALL + CMD_MAX_NUMBERS && static_cast<size_t>(cmd - CMD_CALL) < count)
	{
		actions->Call(row.name, row.numbers[cmd - CMD_CALL]);
	}
	else if (cmd >= CMD_MESSAGE && cmd < CMD_MESSAGE + CMD_MAX_NUMBERS && static_cast<size_t>(cmd - CMD_MESSAGE) < count)
	{
		actions->Message(row.name, row.numbers[cmd - CMD_MESSAGE]);
	}
	else if (cmd >= CMD_COPY && cmd < CMD_COPY + CMD_MAX_NUMBERS && static_cast<size_t>(cmd - CMD_COPY) < count)
	{
		CopyToClipboard(row.numbers[cmd - CMD_COPY]);
	}
}

void Page::CopyToClipboard(const std::string &text)
{
	const std::wstring w = ToWide(text);
	if (!OpenClipboard(wnd))
		return;
	EmptyClipboard();
	HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
	if (mem)
	{
		void *p = GlobalLock(mem);
		memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
		GlobalUnlock(mem);
		if (!SetClipboardData(CF_UNICODETEXT, mem))
			GlobalFree(mem);
	}
	CloseClipboard();
}
