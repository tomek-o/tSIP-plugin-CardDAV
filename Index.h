/** \file
	\brief In-memory index of contacts, used by the CardDAV page (search) and caller name resolution
*/
#ifndef IndexH
#define IndexH

#include "VCard.h"

#include <windows.h>
#include <string>
#include <vector>

/** \brief Digits only; "sip:" prefix and "@host" removed; international "00" and national leading "0" removed.
	"+48 22 123-45-67" and "0048221234567" both give "48221234567" / "221234567" style keys (see NumbersMatch) */
std::string NormalizeNumber(const std::string &number);

/** \brief Removes the optional trunk prefix in brackets: "+49 (0) 30 123" -> "+49  30 123" */
std::string WithoutBracketedTrunk(const std::string &number);

/** \brief Same number: equal, or the shorter one (at least 6 digits) is the end of the longer one
	(national and international form of the same number) */
bool NumbersMatch(const std::string &a, const std::string &b);

/** \brief Case folding for search: Unicode-aware (CharLower), so "Müller" matches "müller" */
std::string FoldCase(const std::string &utf8);

/** \brief One row of the page: a contact with all its numbers, as stored */
struct ContactRow
{
	std::string name;		///< UTF-8
	std::string company;	///< UTF-8, may be empty
	std::string note;		///< UTF-8, may be empty
	std::vector<std::string> numbers;
	std::string key;		///< address of the vCard on the server (identifies the contact for edit / delete)
};

class ContactIndex
{
public:
	ContactIndex(void);
	~ContactIndex(void);

	/** \brief Replace all contacts (called by the sync thread); contacts are kept sorted by name */
	void Replace(const std::vector<VCardContact> &contacts);
	/** \brief Name of the first contact with a matching number; false if none (or number has no digits) */
	bool Lookup(const std::string &number, std::string &name);
	/** \brief Contacts whose name or company contains text (case-insensitive, Unicode-aware), or which have
		a number containing the digits of text (at least 3 digits). At most maxRows, sorted by name. */
	void Search(const std::string &text, size_t maxRows, std::vector<ContactRow> &out);
	/** \brief Copy of the contact with this UID (as read from the server); false if not found */
	bool Get(const std::string &key, VCardContact &out);

	/** \brief Number of contacts */
	unsigned int Size(void);
	/** \brief Changes with every Replace (page refreshes its list when it changes) */
	unsigned int Revision(void);

private:
	ContactIndex(const ContactIndex&);
	ContactIndex& operator=(const ContactIndex&);

	struct Contact
	{
		std::string name;
		std::string company;
		std::string note;
		std::string foldedName;
		std::wstring sortName;				///< for sorting
		std::string foldedCompany;
		std::vector<std::string> numbers;	///< as stored
		std::vector<std::string> keys;		///< NormalizeNumber of each number (for Lookup)
		std::vector<std::string> digits;	///< digits of each number (for Search)
		VCardContact card;					///< the contact as read (href, etag, raw text)
	};
	std::vector<Contact> contacts;
	unsigned int revision;
	CRITICAL_SECTION cs;
};

#endif
