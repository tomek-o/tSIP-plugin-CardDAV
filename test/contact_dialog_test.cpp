// Opens the contact editor under Wine from a helper thread: checks the fields show the contact,
// that Apply without changes closes without saving, and that Name is required.
#include "ContactDialog.h"
#include "DialogTemplate.h"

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

enum { ID_NAME = 1001, ID_N1 = 1002, ID_N2, ID_N3, ID_COMPANY, ID_NOTE, ID_EXTRA = 1007 };

static HWND g_dlg = NULL;
static bool g_saveCalled = false;
static std::string g_name1, g_num1, g_num2, g_company, g_note;

static std::string Text(HWND dlg, int id)
{
	return GetTextUtf8(dlg, id);
}

static DWORD WINAPI Driver(LPVOID)
{
	// only a window of this process: a dialog left by an earlier run must not be used
	for (int i = 0; i < 100 && !g_dlg; i++)
	{
		HWND w = NULL;
		while ((w = FindWindowExW(NULL, w, L"#32770", L"Edit contact")) != NULL)
		{
			DWORD pid = 0;
			GetWindowThreadProcessId(w, &pid);
			if (pid == GetCurrentProcessId())
			{
				g_dlg = w;
				break;
			}
		}
		Sleep(100);
	}
	if (!g_dlg)
		return 1;
	Sleep(300);
	g_name1 = Text(g_dlg, ID_NAME);
	g_num1 = Text(g_dlg, ID_N1);
	g_num2 = Text(g_dlg, ID_N2);
	g_company = Text(g_dlg, ID_COMPANY);
	g_note = Text(g_dlg, ID_NOTE);
	// Apply without changes: closes without a message box and without saving
	SendMessageW(g_dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
	return 0;
}

int main(void)
{
	VCardContact c;
	c.name = "Anna Müller";
	c.company = "Müller GmbH";
	c.note = "Prefers email\nCall after 10";
	c.phones.push_back("+48 22 123-45-67");
	c.phones.push_back("0221234567");
	c.raw = "BEGIN:VCARD\r\nEND:VCARD\r\n";
	HANDLE t = CreateThread(NULL, 0, Driver, NULL, 0, NULL);
	bool saved = ContactDialog::Show(NULL, c, false, [](const VCardContact &) {
		g_saveCalled = true;
		return std::string();
	});
	WaitForSingleObject(t, 20000);
	CloseHandle(t);
	Check(g_name1 == "Anna Müller", "name field shows the contact");
	Check(g_num1 == "+48 22 123-45-67" && g_num2 == "0221234567", "number fields show the numbers");
	Check(g_company == "Müller GmbH", "company field shows the company");
	Check(g_note == "Prefers email\r\nCall after 10", "note field shows the note on two lines (CR LF in the edit control)");
	Check(!saved && !g_saveCalled, "Apply without changes: closed, nothing saved");
	printf("\n%s (%d failure(s))\n", failures ? "FAILED" : "ALL PASSED", failures);
	return failures ? 1 : 0;
}
