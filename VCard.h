/** \file
	\brief vCard (RFC 6350 / RFC 2426) reader and writer for the CardDAV plugin.
	The writer changes only the fields the user edits; all other properties are kept as they are.
*/
#ifndef VCardH
#define VCardH

#include <string>
#include <vector>

struct VCardContact
{
	std::string uid;
	std::string name;				///< UTF-8: FN, or "Given Family" from N
	std::string company;			///< ORG, first component (UTF-8)
	std::string note;				///< NOTE (UTF-8)
	std::vector<std::string> phones;	///< TEL values as stored (UTF-8)
	std::string href;				///< server path of the vCard (from the REPORT response); "" for a new contact
	std::string etag;				///< ETag from the server, sent back as If-Match; "" if the server sent none
	std::string raw;				///< the vCard as read (unfolded lines, CRLF); edits keep everything not changed
};

/** \brief Parse all vCards in text (UTF-8, CRLF or LF, folded lines, quoted-printable).
	Only contacts with a name and at least one TEL are appended to out. */
void ParseVCards(const std::string &text, std::vector<VCardContact> &out);

/** \brief New vCard 3.0 text for a new contact (CRLF lines) with the given UID */
std::string BuildVCard(const VCardContact &c, const std::string &uid);

/** \brief vCard text of an existing contact with the changes from edited applied.
	Fields that did not change (compared with orig) keep their lines; TEL lines keep the TYPE of the
	number at the same position. Other properties (EMAIL, PHOTO, X-...) are kept verbatim.
	\param orig the contact as read (its raw text is changed)
*/
std::string UpdateVCard(const VCardContact &orig, const VCardContact &edited);

#endif
