/** \file
	\brief Settings window of the plugin (opened by tSIP: Settings / Plugins / Settings)
*/
#ifndef SettingsDialogH
#define SettingsDialogH

#include "Config.h"

#include <windows.h>
#include <functional>
#include <string>

namespace SettingsDialog
{

/** \brief Show modal dialog
	\param syncNow called by "Sync now" button (fetch the address book at once)
	\return true if OK was pressed and the values are valid (cfg changed)
*/
bool Show(HWND parent, Config &cfg, std::function<void()> syncNow);

}

#endif
