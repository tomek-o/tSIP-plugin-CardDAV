/** \file
	\brief CardDAV client: fetch all vCards of one address book collection, create and update contacts
*/
#ifndef CardDavH
#define CardDavH

#include "Config.h"
#include "VCard.h"

#include <string>
#include <vector>

/** \brief REPORT addressbook-query with address-data for the collection cfg.url (HTTP Basic auth).
	\return true if the server answered 200 / 207; out holds the parsed contacts (may be empty)
*/
/** \brief Abort every request in progress (from any thread); they fail with "cancelled". Used when stopping. */
void AbortRequests(void);

bool FetchAddressBook(const Config &cfg, std::vector<VCardContact> &out, std::string &error);

/** \brief Create (isNew: PUT with If-None-Match: *) or update (PUT with If-Match: orig.etag) one contact.
	Update: orig is the contact as read (href, etag, raw), edited the new values.
	\return true on 200 / 201 / 204; false with error text (412: changed on the server)
*/
bool SaveContact(const Config &cfg, const VCardContact &orig, const VCardContact &edited, bool isNew, std::string &error);

/** \brief Delete one contact on the server (DELETE with If-Match: its ETag).
	\return true on 200 / 204; false with error text (412: changed on the server)
*/
bool DeleteContact(const Config &cfg, const VCardContact &c, std::string &error);

#endif
