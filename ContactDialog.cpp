#include "ContactDialog.h"

#include "Busy.h"
#include "DialogTemplate.h"

#include <vector>

namespace
{

enum
{
	IDC_NAME = 1001,
	IDC_NUMBER1,
	IDC_NUMBER2,
	IDC_NUMBER3,
	IDC_COMPANY,
	IDC_NOTE,
	IDC_EXTRA_NUMBERS
};

const wchar_t *const TITLE = L"Contact";
const size_t SHOWN_NUMBERS = 3;

struct Context
{
	const VCardContact *orig;		///< as read (edit) or empty (new)
	bool isNew;
	VCardContact result;			///< saved values (valid after OK)
	const ContactDialog::SaveFn *save;
};

void SetText(HWND dlg, int id, const std::string &utf8)
{
	SetDlgItemTextW(dlg, id, ToWide(utf8).c_str());
}

/** \brief Line breaks of a multi-line edit are CR LF; the contact keeps LF only */
std::string ToEditText(const std::string &s)
{
	std::string out;
	for (size_t i = 0; i < s.size(); i++)
	{
		if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r'))
			out += '\r';
		out += s[i];
	}
	return out;
}

std::string FromEditText(const std::string &s)
{
	std::string out;
	for (size_t i = 0; i < s.size(); i++)
	{
		if (s[i] != '\r')
			out += s[i];
	}
	return out;
}

/** \brief Fields -> contact; numbers beyond the three shown are kept as they are */
VCardContact ReadFields(HWND dlg, const VCardContact &orig)
{
	VCardContact c = orig;
	c.name = Trim(GetTextUtf8(dlg, IDC_NAME));
	c.company = Trim(GetTextUtf8(dlg, IDC_COMPANY));
	c.note = Trim(FromEditText(GetTextUtf8(dlg, IDC_NOTE)));
	c.phones.clear();
	const int ids[SHOWN_NUMBERS] = { IDC_NUMBER1, IDC_NUMBER2, IDC_NUMBER3 };
	for (size_t i = 0; i < SHOWN_NUMBERS; i++)
	{
		const std::string number = Trim(GetTextUtf8(dlg, ids[i]));
		if (!number.empty())
			c.phones.push_back(number);
	}
	for (size_t i = SHOWN_NUMBERS; i < orig.phones.size(); i++)
		c.phones.push_back(orig.phones[i]);
	return c;
}

void WriteFields(HWND dlg, const VCardContact &c)
{
	SetText(dlg, IDC_NAME, c.name);
	SetText(dlg, IDC_COMPANY, c.company);
	SetText(dlg, IDC_NOTE, ToEditText(c.note));
	const int ids[SHOWN_NUMBERS] = { IDC_NUMBER1, IDC_NUMBER2, IDC_NUMBER3 };
	for (size_t i = 0; i < SHOWN_NUMBERS; i++)
		SetText(dlg, ids[i], i < c.phones.size() ? c.phones[i] : std::string());
	if (c.phones.size() > SHOWN_NUMBERS)
	{
		char buf[96];
		snprintf(buf, sizeof(buf), "+%u number(s) kept unchanged",
			static_cast<unsigned int>(c.phones.size() - SHOWN_NUMBERS));
		SetText(dlg, IDC_EXTRA_NUMBERS, buf);
	}
}

bool SameContact(const VCardContact &a, const VCardContact &b)
{
	return a.name == b.name && a.company == b.company && a.note == b.note && a.phones == b.phones;
}

void Apply(HWND dlg)
{
	Context *ctx = reinterpret_cast<Context*>(GetWindowLongPtr(dlg, GWLP_USERDATA));
	const VCardContact edited = ReadFields(dlg, *ctx->orig);
	if (edited.name.empty())
	{
		MessageBoxW(dlg, L"Name is required.", TITLE, MB_ICONWARNING);
		SetFocus(GetDlgItem(dlg, IDC_NAME));
		return;
	}
	if (SameContact(edited, *ctx->orig) && !ctx->isNew)
	{
		EndDialog(dlg, IDCANCEL);		// nothing changed: nothing to send
		return;
	}

	if (!ctx->isNew)	// editing an existing contact asks first; adding does not
	{
		const std::wstring question = L"Save changes to contact \"" + ToWide(edited.name) + L"\" on the server?";
		if (MessageBoxW(dlg, question.c_str(), TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES)
			return;
	}

	// the network call runs on a thread: tSIP stays responsive while it waits for the server
	const std::string error = Busy::Run(dlg, [&]() { return (*ctx->save)(edited); });
	if (!error.empty())
	{
		MessageBoxW(dlg, ToWide(error).c_str(), TITLE, MB_ICONERROR);
		return;
	}
	ctx->result = edited;
	EndDialog(dlg, IDOK);
}

INT_PTR CALLBACK DlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG: {
		Context *ctx = reinterpret_cast<Context*>(lParam);
		SetWindowLongPtr(dlg, GWLP_USERDATA, lParam);
		WriteFields(dlg, *ctx->orig);
		SetFocus(GetDlgItem(dlg, IDC_NAME));
		return FALSE;
	}
	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDOK:
			Apply(dlg);
			return TRUE;
		case IDCANCEL:
			EndDialog(dlg, IDCANCEL);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

}	// namespace

bool ContactDialog::Show(HWND owner, VCardContact &contact, bool isNew, const SaveFn &save)
{
	const short L = 8, X = 70, W = 220;
	DialogTemplate t(isNew ? L"New contact" : L"Edit contact", 300, 146);

	t.AddLabel(L, 10, 60, L"Name:");
	t.AddEdit(X, 10, W, IDC_NAME);
	t.AddLabel(L, 24, 60, L"Number #1:");
	t.AddEdit(X, 24, W, IDC_NUMBER1);
	t.AddLabel(L, 38, 60, L"Number #2:");
	t.AddEdit(X, 38, W, IDC_NUMBER2);
	t.AddLabel(L, 52, 60, L"Number #3:");
	t.AddEdit(X, 52, W, IDC_NUMBER3);
	t.AddLabel(L, 66, 60, L"Company:");
	t.AddEdit(X, 66, W, IDC_COMPANY);
	t.AddLabel(L, 82, 60, L"Note:");
	t.AddItem(CLS_EDIT, ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL | WS_BORDER | WS_TABSTOP,
		X, 80, W, 42, IDC_NOTE, L"");
	t.AddItem(CLS_STATIC, SS_LEFT, L, 131, 170, 10, IDC_EXTRA_NUMBERS, L"");

	t.AddItem(CLS_BUTTON, BS_DEFPUSHBUTTON | WS_TABSTOP, 188, 128, 50, 14, IDOK, L"Apply");
	t.AddItem(CLS_BUTTON, BS_PUSHBUTTON | WS_TABSTOP, 242, 128, 50, 14, IDCANCEL, L"Cancel");

	const VCardContact orig = isNew ? VCardContact() : contact;
	Context ctx;
	ctx.orig = &orig;
	ctx.isNew = isNew;
	ctx.save = &save;
	if (DialogBoxIndirectParamW(GetModuleHandleW(NULL), t.Get(), owner, DlgProc, reinterpret_cast<LPARAM>(&ctx)) != IDOK)
		return false;
	contact = ctx.result;
	return true;
}
