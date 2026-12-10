/** \file
	\brief Contact editor (add / edit), modelled on the tSIP Contacts editor: name, three numbers, company, note
*/
#ifndef ContactDialogH
#define ContactDialogH

#include "VCard.h"

#include <windows.h>
#include <functional>
#include <string>

namespace ContactDialog
{

/** \brief Save callback: writes the edited contact to the server; returns "" on success, else the error text
	(the dialog stays open and shows it)
*/
typedef std::function<std::string(const VCardContact &edited)> SaveFn;

/** \brief Modal editor. contact: the contact as read (edit) or empty (new); on Apply and a successful save it
	is replaced by the saved values.
	\return true if the contact was saved
*/
bool Show(HWND owner, VCardContact &contact, bool isNew, const SaveFn &save);

}

#endif
