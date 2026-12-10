/** \file
	\brief Plugin configuration, stored as JSON (CardDAV.cfg) in tSIP profile directory

	All strings are UTF-8. The password is stored encrypted with DPAPI (current Windows user);
	a plain "password" key written by hand is accepted and encrypted on the next start.
*/
#ifndef ConfigH
#define ConfigH

#include <string>

struct Config
{
	/** \brief Full URL of the address book collection,
		e.g. https://cloud.example.com/remote.php/dav/addressbooks/users/tomek/contacts/ */
	std::string url;
	std::string username;
	std::string password;		///< plain text in memory only
	unsigned int syncIntervalMin;	///< contacts are fetched again after this time
	unsigned int timeoutSec;		///< per HTTP request
	bool plainPasswordFound;		///< Load: file held a plain-text password (should be re-saved encrypted)

	enum { MAX_INTERVAL_MIN = 10080, MAX_TIMEOUT_SEC = 120 };

	Config(void);

	enum LoadStatus {
		LOAD_OK = 0,
		LOAD_NOT_FOUND = -1,
		LOAD_INVALID = -2
	};
	int Load(const std::string &path);
	int Save(const std::string &path) const;
};

#endif
