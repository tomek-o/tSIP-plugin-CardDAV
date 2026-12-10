/** \file
	\brief Dialog template built in memory (no .rc file), shared by the plugin's windows
*/
#ifndef DialogTemplateH
#define DialogTemplateH

#include <windows.h>
#include <string>
#include <vector>

// predefined window class atoms for dialog templates
enum
{
	CLS_BUTTON = 0x0080,
	CLS_EDIT = 0x0081,
	CLS_STATIC = 0x0082,
	CLS_COMBOBOX = 0x0085
};

/** \brief In-memory DLGTEMPLATE builder (as in tSIP-plugin-LDAP) */
class DialogTemplate
{
public:
	DialogTemplate(const wchar_t *title, short cx, short cy)
	{
		AddDword(WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT | DS_CENTER);
		AddDword(0);
		countPos = data.size();
		AddWord(0);
		AddWord(0);
		AddWord(0);
		AddWord(cx);
		AddWord(cy);
		AddWord(0);
		AddWord(0);
		AddString(title);
		AddWord(8);
		AddString(L"MS Shell Dlg");
	}

	void AddItem(WORD cls, DWORD style, short x, short y, short cx, short cy, WORD id, const wchar_t *text)
	{
		if (data.size() % 2)
			AddWord(0);
		AddDword(style | WS_CHILD | WS_VISIBLE);
		AddDword(0);
		AddWord(x);
		AddWord(y);
		AddWord(cx);
		AddWord(cy);
		AddWord(id);
		AddWord(0xFFFF);
		AddWord(cls);
		AddString(text);
		AddWord(0);
		data[countPos]++;
	}

	void AddLabel(short x, short y, short cx, const wchar_t *text)
	{
		AddItem(CLS_STATIC, SS_LEFT, x, y + 2, cx, 10, 0xFFFF, text);
	}

	void AddEdit(short x, short y, short cx, WORD id, DWORD extraStyle = 0)
	{
		AddItem(CLS_EDIT, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP | extraStyle, x, y, cx, 12, id, L"");
	}

	LPCDLGTEMPLATEW Get(void) const
	{
		return reinterpret_cast<LPCDLGTEMPLATEW>(&data[0]);
	}

private:
	std::vector<WORD> data;
	size_t countPos;

	void AddWord(WORD w)
	{
		data.push_back(w);
	}
	void AddDword(DWORD d)
	{
		AddWord(LOWORD(d));
		AddWord(HIWORD(d));
	}
	void AddString(const wchar_t *s)
	{
		while (*s)
			AddWord(*s++);
		AddWord(0);
	}
};

// text helpers for dialogs: UTF-8 <-> wide, trimmed text of a control
inline std::wstring ToWide(const std::string &utf8)
{
	int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, NULL, 0);
	if (len <= 1)
		return std::wstring();
	std::wstring w(len, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &w[0], len);
	w.resize(len - 1);
	return w;
}

inline std::string GetTextUtf8(HWND dlg, int id)
{
	HWND wnd = GetDlgItem(dlg, id);
	int len = GetWindowTextLengthW(wnd);
	std::wstring w(len + 1, L'\0');
	GetWindowTextW(wnd, &w[0], len + 1);
	w.resize(len);
	if (w.empty())
		return std::string();
	int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
	std::string s(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
	s.resize(n - 1);
	return s;
}

inline std::string Trim(const std::string &s)
{
	size_t b = s.find_first_not_of(" \t\r\n");
	if (b == std::string::npos)
		return std::string();
	size_t e = s.find_last_not_of(" \t\r\n");
	return s.substr(b, e - b + 1);
}

#endif
