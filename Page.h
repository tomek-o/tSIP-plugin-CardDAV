/** \file
	\brief GUI of the "CardDAV" page of the main tSIP window: search edit, status line, list with one row
	per contact (name, numbers, company), tooltip (company, numbers, note), context menu with
	Call / Message / Copy submenus per number, "Sync now" (F5)

	Search runs at once on each change of the edit text, directly over the in-memory index
	(no network, no thread). Everything here runs in the tSIP main (GUI) thread.
*/
#ifndef PageH
#define PageH

#include "Index.h"

#include <windows.h>
#include <commctrl.h>
#include <string>
#include <vector>

class Page
{
public:
	/** \brief Callbacks into the plugin (GUI thread) */
	class Actions
	{
	public:
		virtual ~Actions()
		{}
		/** \brief Fill rows for text; status is shown under the edit box */
		virtual void Search(const std::string &text, std::vector<ContactRow> &rows, std::string &status) = 0;
		/** \brief Call / message one number of a contact */
		virtual void Call(const std::string &name, const std::string &number) = 0;
		virtual void Message(const std::string &name, const std::string &number) = 0;
		/** \brief Fetch the address book now (F5, context menu) */
		virtual void SyncNow(void) = 0;
		/** \brief Status shown while the search text is empty (sync state, not configured, ...) */
		virtual std::string StatusText(void) = 0;
		/** \brief Changes when the index is replaced: the page searches again */
		virtual unsigned int Revision(void) = 0;
		/** \brief Add a contact / edit the contact with this UID (dialog owned by owner) */
		virtual void AddContact(HWND owner) = 0;
		virtual void EditContact(HWND owner, const std::string &uid) = 0;
		/** \brief Delete the contact with this UID on the server (after a confirmation) */
		virtual void DeleteContact(HWND owner, const std::string &uid) = 0;
	};

	Page(void);
	~Page();

	bool Create(HWND parent, int width, int height, Actions *actions);
	void Destroy(void);
	HWND GetHandle(void) const
	{
		return wnd;
	}

private:
	static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	/** \brief Edit subclass (GWLP_WNDPROC - works also with comctl32 older than v6) */
	static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT OnMessage(UINT msg, WPARAM wParam, LPARAM lParam);
	void Layout(int width, int height);
	void SetSearchIcon(HWND target, HINSTANCE inst);
	void RunSearch(void);
	std::string GetSearchText(void);
	void FillList(void);
	void SetStatus(const std::string &text);
	int SelectedIndex(void) const;
	void OnCallFirst(void);
	void OnTooltip(NMLVGETINFOTIPW *tip);
	void ShowContextMenu(int x, int y);
	void CopyToClipboard(const std::string &text);

	HWND wnd;
	HWND edit;
	HWND icon;			///< search icon left of the edit box
	HWND status;
	HWND list;
	HFONT font;
	WNDPROC editOrigProc;
	Actions *actions;
	std::vector<ContactRow> shown;
	unsigned int revision;		///< index revision the list was built from
	std::string lastSync;		///< sync status last shown (changes: search again, so a failed sync is shown)
};

#endif
