#include "VCard.h"

#include <cctype>
#include <cstdio>
#include <vector>

namespace
{

std::string Upper(const std::string &s)
{
	std::string r = s;
	for (size_t i = 0; i < r.size(); i++)
		r[i] = static_cast<char>(toupper(static_cast<unsigned char>(r[i])));
	return r;
}

std::string Trim(const std::string &s)
{
	const size_t b = s.find_first_not_of(" \t\r\n");
	if (b == std::string::npos)
		return std::string();
	const size_t e = s.find_last_not_of(" \t\r\n");
	return s.substr(b, e - b + 1);
}

int HexVal(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

std::string QuotedPrintableDecode(const std::string &in)
{
	std::string out;
	for (size_t i = 0; i < in.size(); i++)
	{
		if (in[i] == '=' && i + 2 < in.size() && HexVal(in[i + 1]) >= 0 && HexVal(in[i + 2]) >= 0)
		{
			out += static_cast<char>(HexVal(in[i + 1]) * 16 + HexVal(in[i + 2]));
			i += 2;
		}
		else
		{
			out += in[i];
		}
	}
	return out;
}

/** \brief vCard text escapes: \n \, \; \\ */
std::string TextUnescape(const std::string &in)
{
	std::string out;
	for (size_t i = 0; i < in.size(); i++)
	{
		if (in[i] == '\\' && i + 1 < in.size())
		{
			const char c = in[++i];
			out += (c == 'n' || c == 'N') ? '\n' : c;
		}
		else
		{
			out += in[i];
		}
	}
	return out;
}

/** \brief Split on ';' without regard to escapes (enough for N) */
std::vector<std::string> SplitSemicolon(const std::string &s)
{
	std::vector<std::string> parts;
	size_t start = 0;
	for (;;)
	{
		const size_t semi = s.find(';', start);
		parts.push_back(s.substr(start, semi == std::string::npos ? std::string::npos : semi - start));
		if (semi == std::string::npos)
			break;
		start = semi + 1;
	}
	return parts;
}

struct Property
{
	std::string name;		///< upper case, without group ("item1.TEL" -> "TEL")
	std::string group;		///< upper case group ("item1"), may be empty
	std::string groupOrig;	///< group as written
	std::string params;		///< upper case, including leading ';' (may be empty)
	std::string origParams;	///< as written (case kept), including leading ';' (may be empty)
	std::string value;		///< raw value (not decoded)
};

bool SplitProperty(const std::string &line, Property &p)
{
	const size_t colon = line.find(':');
	if (colon == std::string::npos)
		return false;
	std::string head = line.substr(0, colon);
	p.value = line.substr(colon + 1);
	const size_t semi = head.find(';');
	std::string name = semi == std::string::npos ? head : head.substr(0, semi);
	const size_t dot = name.rfind('.');
	p.group.clear();
	p.groupOrig.clear();
	if (dot != std::string::npos)
	{
		p.groupOrig = Trim(name.substr(0, dot));
		p.group = Upper(p.groupOrig);
		name = name.substr(dot + 1);
	}
	p.name = Upper(Trim(name));
	p.origParams = semi == std::string::npos ? std::string() : head.substr(semi);
	p.params = Upper(p.origParams);
	return true;
}

/** \brief Logical lines: folded lines (leading space / tab) joined, quoted-printable soft breaks joined */
std::vector<std::string> LogicalLines(const std::string &text)
{
	std::vector<std::string> physical;
	size_t start = 0;
	while (start <= text.size())
	{
		size_t nl = text.find('\n', start);
		std::string line = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);
		physical.push_back(line);
		if (nl == std::string::npos)
			break;
		start = nl + 1;
	}

	std::vector<std::string> logical;
	for (size_t i = 0; i < physical.size(); i++)
	{
		const std::string &line = physical[i];
		if (!logical.empty() && !line.empty() && (line[0] == ' ' || line[0] == '\t'))
		{
			logical.back() += line.substr(1);
			continue;
		}
		if (!logical.empty())
		{
			std::string &prev = logical.back();
			const size_t colon = prev.find(':');
			const bool qp = colon != std::string::npos && Upper(prev.substr(0, colon)).find("QUOTED-PRINTABLE") != std::string::npos;
			if (qp && !prev.empty() && prev[prev.size() - 1] == '=')
			{
				prev.erase(prev.size() - 1);	// soft line break
				prev += line;
				continue;
			}
		}
		logical.push_back(line);
	}
	return logical;
}

/** \brief vCard text escapes for a value: \\ \, \; and newline */
std::string TextEscape(const std::string &in)
{
	std::string out;
	for (size_t i = 0; i < in.size(); i++)
	{
		const char c = in[i];
		if (c == '\\' || c == ',' || c == ';')
		{
			out += '\\';
			out += c;
		}
		else if (c == '\n' || c == '\r')
		{
			if (c == '\n')
				out += "\\n";
		}
		else
		{
			out += c;
		}
	}
	return out;
}

/** \brief "Anna Maria Müller" -> N:Müller;Anna Maria;;; (family name = last word) */
std::string StructuredName(const std::string &name)
{
	const std::string n = Trim(name);
	const size_t sp = n.find_last_of(' ');
	if (sp == std::string::npos)
		return "N:;" + TextEscape(n) + ";;;";
	return "N:" + TextEscape(n.substr(sp + 1)) + ";" + TextEscape(Trim(n.substr(0, sp))) + ";;;";
}

/** \brief One content line with CRLF, folded at 75 octets (never inside a UTF-8 sequence) */
std::string Fold(const std::string &line)
{
	std::string out;
	size_t pos = 0, limit = 75;
	while (line.size() - pos > limit)
	{
		size_t cut = pos + limit;
		while (cut > pos + 1 && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80)
			cut--;
		out += line.substr(pos, cut - pos) + "\r\n ";
		pos = cut;
		limit = 74;		// the leading space of a continuation line counts too
	}
	return out + line.substr(pos) + "\r\n";
}

/** \brief Number of a TEL value as the parser reads it (no "tel:" prefix) */
std::string TelValue(const std::string &value)
{
	std::string n = Trim(value);
	if (Upper(n.substr(0, 4)) == "TEL:")
		n = Trim(n.substr(4));
	return n;
}

struct TelLine
{
	std::string line;
	std::string group;
	std::string groupOrig;
	std::string params;		///< as written
	std::string value;		///< as the parser reads it
	bool used;
};

}	// namespace

std::string BuildVCard(const VCardContact &c, const std::string &uid)
{
	std::string s = "BEGIN:VCARD\r\nVERSION:3.0\r\n";
	s += Fold("UID:" + TextEscape(uid));
	s += Fold("FN:" + TextEscape(Trim(c.name)));
	s += Fold(StructuredName(c.name));
	if (!Trim(c.company).empty())
		s += Fold("ORG:" + TextEscape(Trim(c.company)));
	for (size_t i = 0; i < c.phones.size(); i++)
		s += Fold("TEL:" + Trim(c.phones[i]));
	if (!Trim(c.note).empty())
		s += Fold("NOTE:" + TextEscape(Trim(c.note)));
	s += "END:VCARD\r\n";
	return s;
}

std::string UpdateVCard(const VCardContact &orig, const VCardContact &edited)
{
	const bool nameChanged = Trim(orig.name) != Trim(edited.name);
	const bool companyChanged = Trim(orig.company) != Trim(edited.company);
	const bool noteChanged = Trim(orig.note) != Trim(edited.note);
	const bool numbersChanged = orig.phones != edited.phones;

	// split the stored text into lines (raw is CRLF-separated, unfolded)
	std::vector<std::string> lines;
	size_t start = 0;
	while (start < orig.raw.size())
	{
		size_t end = orig.raw.find("\r\n", start);
		if (end == std::string::npos)
			end = orig.raw.size();
		lines.push_back(orig.raw.substr(start, end - start));
		start = end + 2;
	}

	// Numbers: a number that is still there keeps its original line (type, group, format).
	// A changed number takes over the parameters of a number that is gone. New numbers are plain TEL.
	std::vector<TelLine> tels;
	for (size_t i = 0; i < lines.size(); i++)
	{
		Property p;
		if (SplitProperty(lines[i], p) && p.name == "TEL")
		{
			TelLine t;
			t.line = lines[i];
			t.group = p.group;
			t.groupOrig = p.groupOrig;
			t.params = p.origParams;
			t.value = TelValue(p.value);
			t.used = false;
			tels.push_back(t);
		}
	}
	std::vector<std::string> telOut;			// TEL lines to write (numbersChanged only)
	std::vector<std::string> keepGroups;
	if (numbersChanged)
	{
		std::vector<int> unmatched;
		for (size_t k = 0; k < edited.phones.size(); k++)
		{
			const std::string e = Trim(edited.phones[k]);
			bool found = false;
			for (size_t j = 0; j < tels.size() && !found; j++)
			{
				if (!tels[j].used && tels[j].value == e)
				{
					tels[j].used = true;
					found = true;
					telOut.push_back(tels[j].line);
					if (!tels[j].group.empty())
						keepGroups.push_back(tels[j].group);
				}
			}
			if (!found)
			{
				unmatched.push_back(static_cast<int>(k));
				telOut.push_back(std::string());		// filled below, keeps the order
			}
		}
		size_t freeIdx = 0;
		for (size_t u = 0; u < unmatched.size(); u++)
		{
			const std::string e = Trim(edited.phones[unmatched[u]]);
			while (freeIdx < tels.size() && tels[freeIdx].used)
				freeIdx++;
			std::string line = "TEL:" + e;
			if (freeIdx < tels.size())
			{
				const TelLine &t = tels[freeIdx];
				tels[freeIdx].used = true;
				const bool uri = Upper(t.params).find("VALUE=URI") != std::string::npos;
				line = (t.group.empty() ? std::string() : t.groupOrig + ".") + "TEL" + t.params + ":" + (uri ? "tel:" : "") + e;
				if (!t.group.empty())
					keepGroups.push_back(t.group);
			}
			// telOut slot of this number: the unmatched ones are the empty strings, in order
			size_t seen = 0;
			for (size_t o = 0; o < telOut.size(); o++)
			{
				if (telOut[o].empty() && seen++ == u)
				{
					telOut[o] = line;
					break;
				}
			}
		}
	}
	// groups whose TEL is gone (e.g. "item1.TEL" with "item1.X-ABLabel") are removed as a whole
	std::vector<std::string> removedGroups;
	if (numbersChanged)
	{
		for (size_t j = 0; j < tels.size(); j++)
		{
			if (tels[j].group.empty())
				continue;
			bool kept = false;
			for (size_t g = 0; g < keepGroups.size(); g++)
				kept = kept || keepGroups[g] == tels[j].group;
			if (!kept)
				removedGroups.push_back(tels[j].group);
		}
	}

	std::string out;
	std::string orgRest;		// ORG components after the company (kept when the company changes)
	bool endSeen = false;
	for (size_t i = 0; i < lines.size(); i++)
	{
		Property p;
		const bool isProp = SplitProperty(lines[i], p);
		if (isProp && (p.name == "END" && Upper(Trim(p.value)) == "VCARD"))
		{
			endSeen = true;
			// new or changed lines go before END
			if (nameChanged)
				out += Fold("FN:" + TextEscape(Trim(edited.name))) + Fold(StructuredName(edited.name));
			if (companyChanged && !Trim(edited.company).empty())
				out += Fold("ORG:" + TextEscape(Trim(edited.company)) + orgRest);
			if (noteChanged && !Trim(edited.note).empty())
				out += Fold("NOTE:" + TextEscape(Trim(edited.note)));
			for (size_t k = 0; k < telOut.size(); k++)
				out += Fold(telOut[k]);
			out += lines[i] + "\r\n";
			continue;
		}
		if (isProp && (p.name == "FN" || p.name == "N") && nameChanged)
			continue;
		if (isProp && p.name == "ORG")
		{
			if (companyChanged)
			{
				// keep the department components: ORG:company;dept1;dept2
				const size_t semi = p.value.find(';');
				orgRest = semi == std::string::npos ? std::string() : p.value.substr(semi);
				continue;
			}
		}
		if (isProp && p.name == "NOTE" && noteChanged)
			continue;
		if (isProp && p.name == "TEL" && numbersChanged)
			continue;
		if (isProp && !p.group.empty() && numbersChanged)
		{
			bool gone = false;
			for (size_t g = 0; g < removedGroups.size(); g++)
				gone = gone || removedGroups[g] == p.group;
			if (gone)
				continue;
		}
		out += Fold(lines[i]);
	}
	if (!endSeen)
		return out + "END:VCARD\r\n";
	return out;
}

void ParseVCards(const std::string &text, std::vector<VCardContact> &out)
{
	VCardContact cur;
	std::string fn, nName, org, note, raw;
	bool inCard = false;

	const std::vector<std::string> lines = LogicalLines(text);
	for (size_t i = 0; i < lines.size(); i++)
	{
		Property p;
		if (inCard)
			raw += lines[i] + "\r\n";
		if (!SplitProperty(lines[i], p))
			continue;
		const bool qp = p.params.find("QUOTED-PRINTABLE") != std::string::npos;
		const std::string value = qp ? QuotedPrintableDecode(p.value) : p.value;

		if (p.name == "BEGIN" && Upper(Trim(value)) == "VCARD")
		{
			cur = VCardContact();
			fn.clear();
			nName.clear();
			org.clear();
			note.clear();
			raw = lines[i] + "\r\n";
			inCard = true;
		}
		else if (p.name == "END" && Upper(Trim(value)) == "VCARD")
		{
			if (inCard)
			{
				cur.name = !fn.empty() ? fn : nName;
				cur.company = org;
				cur.note = note;
				cur.raw = raw;
				if (!cur.name.empty())		// contacts without numbers are kept (listed, for editing later)
					out.push_back(cur);
			}
			inCard = false;
		}
		else if (inCard)
		{
			if (p.name == "FN")
			{
				fn = Trim(TextUnescape(value));
			}
			else if (p.name == "N")
			{
				// N:family;given;additional;prefix;suffix
				const std::vector<std::string> parts = SplitSemicolon(value);
				const std::string family = parts.size() > 0 ? Trim(TextUnescape(parts[0])) : std::string();
				const std::string given = parts.size() > 1 ? Trim(TextUnescape(parts[1])) : std::string();
				nName = Trim(given + (given.empty() || family.empty() ? "" : " ") + family);
			}
			else if (p.name == "ORG")
			{
				// ORG:company;department;...
				const std::vector<std::string> parts = SplitSemicolon(value);
				org = Trim(TextUnescape(parts.empty() ? std::string() : parts[0]));
			}
			else if (p.name == "NOTE")
			{
				note = Trim(TextUnescape(value));
			}
			else if (p.name == "UID")
			{
				cur.uid = Trim(TextUnescape(value));
			}
			else if (p.name == "TEL")
			{
				std::string number = Trim(value);
				if (Upper(number.substr(0, 4)) == "TEL:")		// vCard 4.0 URI form
					number = Trim(number.substr(4));
				if (!number.empty())
					cur.phones.push_back(number);
			}
		}
	}
}
