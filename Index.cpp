#include "Index.h"

#include <algorithm>

namespace
{

const size_t MIN_SUFFIX_DIGITS = 6;
const size_t MIN_KEY_DIGITS = 4;		// shorter numbers (short codes, extensions) are not used for caller names
const size_t MIN_SEARCH_DIGITS = 3;	// digits needed in the search text to match numbers

std::string DigitsOf(const std::string &s)
{
	std::string d;
	for (size_t i = 0; i < s.size(); i++)
	{
		if (s[i] >= '0' && s[i] <= '9')
			d += s[i];
	}
	return d;
}

std::string Trim(const std::string &s)
{
	size_t b = s.find_first_not_of(" \t");
	if (b == std::string::npos)
		return std::string();
	size_t e = s.find_last_not_of(" \t");
	return s.substr(b, e - b + 1);
}

}	// namespace

std::string FoldCase(const std::string &utf8)
{
	if (utf8.empty())
		return std::string();
	const int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), NULL, 0);
	if (wlen <= 0)
		return utf8;
	std::wstring w(wlen, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), &w[0], wlen);
	CharLowerBuffW(&w[0], static_cast<DWORD>(w.size()));
	const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), wlen, NULL, 0, NULL, NULL);
	if (len <= 0)
		return utf8;
	std::string out(len, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), wlen, &out[0], len, NULL, NULL);
	return out;
}

/** \brief "+49 (0) 30 123" -> "+49  30 123": the optional trunk prefix in brackets is not part of the number */
std::string WithoutBracketedTrunk(const std::string &number)
{
	std::string s = number;
	for (size_t pos = 0; (pos = s.find("(0)", pos)) != std::string::npos; )
		s.erase(pos, 3);
	return s;
}

std::string NormalizeNumber(const std::string &number)
{
	std::string s = WithoutBracketedTrunk(number);
	if (s.size() >= 4 && s.compare(0, 4, "sip:") == 0)
		s.erase(0, 4);
	const size_t at = s.find('@');
	if (at != std::string::npos)
		s.erase(at);
	std::string d = DigitsOf(s);
	if (d.compare(0, 2, "00") == 0)
		d.erase(0, 2);
	else if (!d.empty() && d[0] == '0')
		d.erase(0, 1);
	return d;
}

bool NumbersMatch(const std::string &a, const std::string &b)
{
	if (a.empty() || b.empty())
		return false;
	if (a == b)
		return true;
	const std::string &shorter = a.size() <= b.size() ? a : b;
	const std::string &longer = a.size() <= b.size() ? b : a;
	if (shorter.size() < MIN_SUFFIX_DIGITS)
		return false;
	return longer.size() > shorter.size() &&
		longer.compare(longer.size() - shorter.size(), shorter.size(), shorter) == 0;
}

ContactIndex::ContactIndex(void): revision(0)
{
	InitializeCriticalSection(&cs);
}

ContactIndex::~ContactIndex(void)
{
	DeleteCriticalSection(&cs);
}

void ContactIndex::Replace(const std::vector<VCardContact> &in)
{
	std::vector<Contact> fresh;
	for (size_t i = 0; i < in.size(); i++)
	{
		Contact c;
		c.card = in[i];
		c.name = in[i].name;
		c.company = in[i].company;
		c.note = in[i].note;
		c.foldedName = FoldCase(c.name);
		{
			const int n = MultiByteToWideChar(CP_UTF8, 0, c.name.c_str(), -1, NULL, 0);
			if (n > 0)
			{
				c.sortName.assign(n, L'\0');
				MultiByteToWideChar(CP_UTF8, 0, c.name.c_str(), -1, &c.sortName[0], n);
			}
		}
		c.foldedCompany = FoldCase(c.company);
		for (size_t j = 0; j < in[i].phones.size(); j++)
		{
			c.numbers.push_back(in[i].phones[j]);
			c.keys.push_back(NormalizeNumber(in[i].phones[j]));
			c.digits.push_back(DigitsOf(in[i].phones[j]));
		}
		fresh.push_back(c);		// with or without numbers: lookup uses the numbers, the list shows all
	}
	// sorted like the tSIP contacts list: locale-aware, case-insensitive (not by UTF-8 bytes)
	std::stable_sort(fresh.begin(), fresh.end(), [](const Contact &a, const Contact &b) {
		return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, a.sortName.c_str(), -1, b.sortName.c_str(), -1) == CSTR_LESS_THAN;
	});

	EnterCriticalSection(&cs);
	contacts.swap(fresh);
	revision++;
	LeaveCriticalSection(&cs);
}

bool ContactIndex::Lookup(const std::string &number, std::string &name)
{
	const std::string key = NormalizeNumber(number);
	if (key.size() < MIN_KEY_DIGITS)
		return false;
	bool found = false;
	EnterCriticalSection(&cs);
	for (size_t i = 0; i < contacts.size() && !found; i++)
	{
		for (size_t j = 0; j < contacts[i].keys.size(); j++)
		{
			const std::string &k = contacts[i].keys[j];
			if (k.size() >= MIN_KEY_DIGITS && NumbersMatch(key, k))
			{
				name = contacts[i].name;
				found = true;
				break;
			}
		}
	}
	LeaveCriticalSection(&cs);
	return found;
}

void ContactIndex::Search(const std::string &text, size_t maxRows, std::vector<ContactRow> &out)
{
	out.clear();
	const std::string t = Trim(text);
	const std::string folded = FoldCase(t);		// empty text: every contact matches
	const std::string td = DigitsOf(t);

	EnterCriticalSection(&cs);
	for (size_t i = 0; i < contacts.size() && out.size() < maxRows; i++)
	{
		const Contact &c = contacts[i];
		bool hit = t.empty() ||
			c.foldedName.find(folded) != std::string::npos ||
			c.foldedCompany.find(folded) != std::string::npos;
		if (!hit && td.size() >= MIN_SEARCH_DIGITS)
		{
			for (size_t j = 0; j < c.digits.size() && !hit; j++)
				hit = c.digits[j].find(td) != std::string::npos;
		}
		if (hit)
		{
			ContactRow r;
			r.name = c.name;
			r.company = c.company;
			r.note = c.note;
			r.numbers = c.numbers;
			r.key = c.card.href;
			out.push_back(r);
		}
	}
	LeaveCriticalSection(&cs);
}

unsigned int ContactIndex::Size(void)
{
	EnterCriticalSection(&cs);
	const unsigned int n = static_cast<unsigned int>(contacts.size());
	LeaveCriticalSection(&cs);
	return n;
}

bool ContactIndex::Get(const std::string &key, VCardContact &out)
{
	EnterCriticalSection(&cs);
	bool found = false;
	for (size_t i = 0; i < contacts.size() && !found; i++)
	{
		if (!key.empty() && contacts[i].card.href == key)
		{
			out = contacts[i].card;
			found = true;
		}
	}
	LeaveCriticalSection(&cs);
	return found;
}

unsigned int ContactIndex::Revision(void)
{
	EnterCriticalSection(&cs);
	const unsigned int r = revision;
	LeaveCriticalSection(&cs);
	return r;
}
