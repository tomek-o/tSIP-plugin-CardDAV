// Test harness: plugin sources (CardDav, VCard, Config, Index, Sync) against a live Radicale server.
// HostLog is a stub that prints to stdout; HostInvoke is not needed here.
#include "CardDav.h"
#include "Config.h"
#include "Host.h"
#include "Index.h"
#include "Sync.h"
#include "VCard.h"

#include <winsock2.h>
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

static int failures = 0;

void HostLog(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	printf("LOG: ");
	vprintf(fmt, ap);
	printf("\n");
	va_end(ap);
}

int HostInvoke(const char *, const Json::Value &, Json::Value &)
{
	return -1;
}

static void Check(bool ok, const char *what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		failures++;
}

static Config MakeConfig(const std::string &url, const std::string &user, const std::string &pass)
{
	Config c;
	c.url = url;
	c.username = user;
	c.password = pass;
	c.timeoutSec = 10;
	c.syncIntervalMin = 60;
	return c;
}

/** \brief The writes test contact (its name changes if a stale save ever got through) */
static bool IsTestName(const std::string &name)
{
	return name == "Test Added Contact" || name == "Stale Name";
}

int main(void)
{
	const std::string base = "http://127.0.0.1:5232/tomek/contacts/";

	// 1. Config round trip (DPAPI password)
	{
		const char *path = "cfg_test.cfg";
		Config c = MakeConfig(base, "tomek", "test123");
		Check(c.Save(path) == 0, "config save");
		Config r;
		Check(r.Load(path) == Config::LOAD_OK, "config load");
		Check(r.url == base && r.username == "tomek", "config url/user round trip");
		Check(r.password == "test123", "config password round trip (DPAPI)");
		Check(!r.plainPasswordFound, "encrypted password is not flagged for re-save");
		DeleteFileA(path);

		// hand-edited values: wrong types and out-of-range numbers must not throw or overflow
		const char *bad = "{\"url\":5,\"username\":{},\"password\":\"pw\",\"syncIntervalMin\":\"30\",\"timeoutSec\":-1}";
		FILE *f = fopen(path, "wb");
		fputs(bad, f);
		fclose(f);
		Config b;
		bool threw = false;
		int st = -99;
		try { st = b.Load(path); } catch (...) { threw = true; }
		Check(!threw && st == Config::LOAD_OK, "config with wrong value types loads without throwing");
		Check(b.syncIntervalMin == 60 && b.timeoutSec == 20 && b.url.empty(), "wrong types give defaults");
		Check(b.plainPasswordFound && b.password == "pw", "plain-text password flagged for encrypted re-save");
		f = fopen(path, "wb");
		fputs("{\"syncIntervalMin\":100000,\"timeoutSec\":9999}", f);
		fclose(f);
		Config h;
		h.Load(path);
		Check(h.syncIntervalMin == Config::MAX_INTERVAL_MIN && h.timeoutSec == Config::MAX_TIMEOUT_SEC, "huge values are clamped");
		DeleteFileA(path);
	}

	// 1b. Writer details from the code review
	{
		// unchanged numbers keep their line (case of params, group + label); a gone number takes its group with it
		const std::string card =
			"BEGIN:VCARD\r\nVERSION:3.0\r\nUID:rv1\r\nFN:Rev One\r\nN:One;Rev;;;\r\n"
			"item1.TEL;type=cell;type=pref:+48 600 111 222\r\nitem1.X-ABLabel:Mobile\r\n"
			"item2.TEL;TYPE=WORK:+48 22 333 44 55\r\nitem2.X-ABLabel:Office\r\nEND:VCARD\r\n";
		std::vector<VCardContact> v;
		ParseVCards(card, v);
		Check(v.size() == 1 && v[0].phones.size() == 2, "review card parsed");
		VCardContact e = v[0];
		e.phones.erase(e.phones.begin() + 1);		// remove the office number
		const std::string u = UpdateVCard(v[0], e);
		Check(u.find("item1.TEL;type=cell;type=pref:+48 600 111 222") != std::string::npos, "kept number: line unchanged (param case, group)");
		Check(u.find("item2") == std::string::npos && u.find("Office") == std::string::npos, "removed number: its group goes too");

		e = v[0];
		e.phones[1] = "+48 22 999 88 77";		// changed number keeps the type of the number it replaces
		const std::string u2 = UpdateVCard(v[0], e);
		Check(u2.find("item2.TEL;TYPE=WORK:+48 22 999 88 77") != std::string::npos && u2.find("Office") != std::string::npos,
			"changed number takes over group and TYPE");

		// vCard 4.0 URI numbers stay URIs
		const std::string card4 = "BEGIN:VCARD\r\nVERSION:4.0\r\nUID:rv4\r\nFN:Four\r\nTEL;VALUE=uri:tel:+48123456789\r\nEND:VCARD\r\n";
		std::vector<VCardContact> v4;
		ParseVCards(card4, v4);
		VCardContact e4 = v4[0];
		e4.phones[0] = "+48987654321";
		const std::string u4 = UpdateVCard(v4[0], e4);
		Check(u4.find("TEL;VALUE=uri:tel:+48987654321") != std::string::npos, "vCard 4.0 number is written as tel: URI");

		// long lines are folded at 75 octets and read back as one line
		VCardContact lg;
		lg.name = "Long";
		lg.note = std::string(200, 'x') + " \xC3\xA9\xC3\xA9\xC3\xA9 end";
		const std::string built = BuildVCard(lg, "long-1");
		bool tooLong = false;
		for (size_t pos = 0; pos < built.size(); )
		{
			size_t nl = built.find("\r\n", pos);
			if (nl == std::string::npos) break;
			if (nl - pos > 75) tooLong = true;
			pos = nl + 2;
		}
		std::vector<VCardContact> lb;
		ParseVCards(built, lb);
		Check(!tooLong, "no line longer than 75 octets");
		Check(lb.size() == 1 && lb[0].note == lg.note, "folded note reads back unchanged");

		Check(NormalizeNumber("+49 (0) 30 123456") == NormalizeNumber("+49 30 123456"), "(0) trunk prefix is ignored");
	}

	// 1c. Contacts are identified by their address on the server, not by UID
	{
		VCardContact a, b, c;
		a.name = "Twin A"; a.uid = "same-uid"; a.href = "/u/c/a.vcf"; a.etag = "\"1\""; a.phones.push_back("+48 22 100 20 30");
		b.name = "Twin B"; b.uid = "same-uid"; b.href = "/u/c/b.vcf"; b.etag = "\"2\""; b.phones.push_back("+48 22 100 20 31");
		c.name = "No Uid"; c.href = "/u/c/c.vcf"; c.etag = "\"3\"";
		std::vector<VCardContact> in;
		in.push_back(a); in.push_back(b); in.push_back(c);
		ContactIndex ix;
		ix.Replace(in);
		std::vector<ContactRow> rows;
		ix.Search("", 10, rows);
		Check(rows.size() == 3 && rows[0].key != rows[1].key && rows[1].key != rows[2].key, "rows with the same UID have different keys");
		bool twinsOk = true;
		for (size_t i = 0; i < rows.size(); i++)
		{
			VCardContact got;
			if (!ix.Get(rows[i].key, got) || got.href != rows[i].key || got.name != rows[i].name)
				twinsOk = false;
		}
		Check(twinsOk, "Get(key) returns the contact of that row (same UID, no UID)");
		VCardContact none;
		Check(!ix.Get("", none) && !ix.Get("/u/c/missing.vcf", none), "Get with empty or unknown key finds nothing");
	}

	// 1d. Stop aborts a request in progress (server that never answers) instead of waiting for the timeout
	{
		WSADATA wsa;
		WSAStartup(MAKEWORD(2, 2), &wsa);
		SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		sockaddr_in addr;
		memset(&addr, 0, sizeof(addr));
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port = 0;
		const bool listening = ls != INVALID_SOCKET && bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && listen(ls, 4) == 0;
		int len = sizeof(addr);
		if (listening && getsockname(ls, reinterpret_cast<sockaddr*>(&addr), &len) == 0)
		{
			char url[96];
			snprintf(url, sizeof(url), "http://127.0.0.1:%u/x/y/", static_cast<unsigned int>(ntohs(addr.sin_port)));
			Config slow = MakeConfig(url, "u", "p");
			slow.timeoutSec = 60;		// without the abort, Stop would wait about this long
			ContactIndex ix;
			AddressBookSync sy;
			Check(sy.Start(slow, &ix), "sync against a silent server starts");
			Sleep(1500);				// the request is sent and waits for an answer
			Check(sy.StatusText() == "Syncing...", "silent server: still syncing");
			// Wine does not cancel a blocked synchronous WinHTTP call when its handle is closed, and ignores the
			// receive timeout, so the abort itself can only be timed on real Windows. Under Wine the server side
			// is dropped instead, which still checks that Stop returns once the blocked call ends.
			const bool wine = GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version") != NULL;
			if (wine)
			{
				closesocket(ls);
				ls = INVALID_SOCKET;
			}
			const DWORD t0 = GetTickCount();
			sy.Stop();
			const DWORD ms = GetTickCount() - t0;
			printf("  Stop took %lu ms%s\n", static_cast<unsigned long>(ms), wine ? " (Wine: server connection dropped)" : "");
			if (wine)
			{
				printf("SKIP: abort of a request in progress is not testable under Wine (run this test on Windows)\n");
				Check(ms < 10000, "Stop returns after the blocked request ends");
			}
			else
			{
				Check(ms < 5000, "Stop aborts the request in progress (no wait for the timeout)");
			}
		}
		else
		{
			Check(false, "test listener for the abort test");
		}
		if (ls != INVALID_SOCKET)
			closesocket(ls);
		WSACleanup();
	}

	// 2. Fetch with correct password
	std::vector<VCardContact> contacts;
	std::string error;
	Config good = MakeConfig(base, "tomek", "test123");
	bool ok = FetchAddressBook(good, contacts, error);
	Check(ok, ("fetch OK" + (ok ? std::string() : " - " + error)).c_str());
	printf("contacts parsed: %u\n", (unsigned)contacts.size());
	Check(contacts.size() >= 9, "at least 9 contacts: all with a name, including the one without a number");
	for (size_t i = 0; i < contacts.size(); i++)
	{
		printf("  [%s] %s:", contacts[i].uid.c_str(), contacts[i].name.c_str());
		for (size_t j = 0; j < contacts[i].phones.size(); j++)
			printf(" <%s>", contacts[i].phones[j].c_str());
		printf("\n");
	}
	if (contacts.size() == 2)
	{
		Check(contacts[0].name == "Anna Müller" || contacts[1].name == "Anna Müller", "umlaut name UTF-8 intact");
		Check(contacts[0].name == "Jörg Smith" || contacts[1].name == "Jörg Smith", "QP-encoded FN decoded");
	}

	// 3. Index and matching
	ContactIndex index;
	index.Replace(contacts);
	std::string name;
	Check(index.Lookup("+48 22 123-45-67", name) && name == "Anna Müller", "lookup +48 22 123-45-67 -> Anna");
	Check(index.Lookup("0221234567", name) && name == "Anna Müller", "lookup national 0221234567 -> Anna");
	Check(index.Lookup("0048221234567", name) && name == "Anna Müller", "lookup 0048221234567 -> Anna");
	Check(index.Lookup("+15550100", name) && name == "Jörg Smith", "lookup +15550100 -> Jörg");
	Check(!index.Lookup("+49 30 999999", name), "unknown number not found");
	Check(!index.Lookup("anonymous", name), "no digits not found");

	// 3b. Search for the page: one row per contact
	std::vector<ContactRow> rows;
	index.Search("ANNA", 200, rows);
	Check(rows.size() == 1 && rows[0].name == "Anna Müller" && rows[0].numbers.size() == 2,
		"search by name (case-insensitive): 1 contact row with 2 numbers");
	Check(rows.size() == 1 && rows[0].company == "Müller GmbH", "row carries company (ORG)");
	Check(rows.size() == 1 && rows[0].note == "Prefers email, call after 5pm", "row carries note (NOTE, escaped comma)");
	index.Search("0221", 200, rows);
	Check(rows.size() == 2 && (rows[0].name == "Anna Müller" || rows[1].name == "Anna Müller"), "search by digits 0221: Anna and Katarzyna (same national number)");
	index.Search("smith", 200, rows);
	Check(rows.size() == 1 && rows[0].name == "Jörg Smith", "search by name fragment 'smith'");
	index.Search("MÜLLER", 200, rows);
	Check(rows.size() == 1, "Unicode search: MÜLLER matches Müller");
	index.Search("müller", 200, rows);
	Check(rows.size() == 1, "Unicode search: müller matches Müller");
	index.Search("gmbh", 200, rows);
	Check(rows.size() == 1 && rows[0].name == "Anna Müller", "search by company fragment 'gmbh' (ASCII)");
	index.Search("99999", 200, rows);
	Check(rows.empty(), "search with no match -> no rows");
	index.Search("   ", 200, rows);
	Check(rows.size() >= 9, "blank search -> all contacts listed");
	index.Search("48", 200, rows);
	Check(rows.empty(), "1-2 digit search does not match numbers (only names)");
	Check(index.Revision() >= 1, "revision counts index replacements");

	// 4. Wrong password -> error, no contacts
	std::vector<VCardContact> none;
	std::string err2;
	bool bad = FetchAddressBook(MakeConfig(base, "tomek", "wrong"), none, err2);
	Check(!bad && none.empty(), "wrong password rejected");
	printf("  error: %s\n", err2.c_str());

	// 5. Unreachable server
	std::vector<VCardContact> none2;
	std::string err3;
	bool unreachable = FetchAddressBook(MakeConfig("http://127.0.0.1:5999/x/", "a", "b"), none2, err3);
	Check(!unreachable, "unreachable server reports failure");
	printf("  error: %s\n", err3.c_str());

	// 6. Sync thread: starts, fills index, status text, stops
	ContactIndex index2;
	AddressBookSync sync;
	Check(sync.Start(good, &index2), "sync thread start");
	Sleep(3000);
	Check(index2.Size() >= 9, "sync thread filled index (at least 9 contacts)");
	printf("  status: %s\n", sync.StatusText().c_str());
	sync.SyncNow();			// "Sync now": wakes the thread before the (60 min) interval
	Sleep(2000);
	Check(index2.Size() >= 9, "sync now: index still at least 9 contacts");
	sync.Stop();
	Check(!sync.IsRunning(), "sync thread stopped");

	// 7. vCard writer, offline: build -> parse round trip with escapes
	{
		VCardContact c;
		c.name = "Zoë, Øster; Jr";
		c.company = "Firma, Dział";
		c.note = "line1\nline2, x";
		c.phones.push_back("+45 20 12 34 56");
		c.phones.push_back("0221234567");
		std::vector<VCardContact> back;
		ParseVCards(BuildVCard(c, "uid-build-1"), back);
		Check(back.size() == 1 && back[0].name == c.name, "built vCard: name round trip (escaped , and ;)");
		Check(back.size() == 1 && back[0].company == c.company, "built vCard: company round trip");
		Check(back.size() == 1 && back[0].note == c.note, "built vCard: note round trip (newline)");
		Check(back.size() == 1 && back[0].phones == c.phones && back[0].uid == "uid-build-1", "built vCard: numbers and uid");
	}

	// 8. vCard update, offline: unknown properties and TEL types are kept, changed fields replaced
	{
		const std::string text = "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:uid-upd\r\nFN:Old Name\r\nN:Name;Old;;;\r\n"
			"ORG:Acme;Sales\r\nEMAIL:a@example.com\r\nX-CUSTOM:keep me\r\nTEL;TYPE=CELL:+48 600 000 001\r\n"
			"TEL;TYPE=WORK:+48 22 000 00 02\r\nNOTE:old note\r\nEND:VCARD\r\n";
		std::vector<VCardContact> cs;
		ParseVCards(text, cs);
		Check(cs.size() == 1, "update: sample parsed");
		if (cs.size() == 1)
		{
			const VCardContact orig = cs[0];
			VCardContact ed = orig;
			ed.name = "New Name";
			ed.phones.clear();
			ed.phones.push_back("+48 600 000 001");
			ed.phones.push_back("+48 22 000 00 99");
			const std::string out = UpdateVCard(orig, ed);
			Check(out.find("EMAIL:a@example.com") != std::string::npos, "update keeps EMAIL");
			Check(out.find("X-CUSTOM:keep me") != std::string::npos, "update keeps X- property");
			Check(out.find("ORG:Acme;Sales") != std::string::npos, "unchanged ORG kept verbatim");
			Check(out.find("TEL;TYPE=CELL:+48 600 000 001") != std::string::npos, "first number keeps its TYPE");
			Check(out.find("TEL;TYPE=WORK:+48 22 000 00 99") != std::string::npos, "second number keeps its TYPE");
			std::vector<VCardContact> back;
			ParseVCards(out, back);
			Check(back.size() == 1 && back[0].name == "New Name", "updated name read back");
			Check(back.size() == 1 && back[0].phones == ed.phones, "updated numbers read back");
			Check(back.size() == 1 && back[0].note == "old note", "unchanged note kept");

			VCardContact comp = orig;
			comp.company = "Acme Ltd";
			const std::string out2 = UpdateVCard(orig, comp);
			Check(out2.find("ORG:Acme Ltd;Sales") != std::string::npos, "company change keeps the department");
		}
	}

	// 9. Server writes in their own address book "writes" (so the counts above stay the same)
	{
		const std::string wbase = "http://127.0.0.1:5232/tomek/writes/";
		Config w = MakeConfig(wbase, "tomek", "test123");
		std::vector<VCardContact> before;
		std::string err;
		if (!FetchAddressBook(w, before, err))
		{
			printf("  writes address book not reachable (%s): create it with MKCOL, see test/seed_radicale.sh\n", err.c_str());
			Check(false, "writes address book reachable");
		}
		else
		{
			VCardContact cur;		// copy of the listed contact (the lists are replaced by later fetches)
			bool have = false;
			for (size_t i = 0; i < before.size() && !have; i++)
				if (IsTestName(before[i].name))
				{
					cur = before[i];
					have = true;
				}
			if (!have)
			{
				VCardContact added;
				added.name = "Test Added Contact";
				added.company = "Test Co";
				added.phones.push_back("+48 500 111 222");
				Check(SaveContact(w, VCardContact(), added, true, err), "add contact on server (If-None-Match: *)");
				if (!err.empty()) printf("  %s\n", err.c_str());
				std::vector<VCardContact> after;
				FetchAddressBook(w, after, err);
				for (size_t i = 0; i < after.size() && !have; i++)
					if (IsTestName(after[i].name))
					{
						cur = after[i];
						have = true;
					}
			}
			Check(have, "added contact listed");
			if (have)
			{
				Check(!cur.href.empty() && !cur.etag.empty(), "listed contact has href and ETag");
				const VCardContact orig = cur;
				VCardContact ed = orig;
				ed.name = "Test Added Contact";
				ed.phones.clear();
				ed.phones.push_back("+48 500 111 222");
				ed.phones.push_back("+48 500 111 333");
				char note[64];
				snprintf(note, sizeof(note), "edited %lu", static_cast<unsigned long>(time(NULL)));
				ed.note = note;		// changed content: the server gives a new ETag every run
				Check(SaveContact(w, orig, ed, false, err), "edit contact on server (If-Match with ETag)");
				if (!err.empty()) printf("  %s\n", err.c_str());
				std::vector<VCardContact> after;
				FetchAddressBook(w, after, err);
				bool seen = false;
				for (size_t i = 0; i < after.size(); i++)
					if (IsTestName(after[i].name) && after[i].phones.size() == 2)
						seen = true;
				Check(seen, "edit visible on the server (2 numbers)");

				VCardContact stale = orig;		// old ETag: the server changed the contact already
				stale.name = "Stale Name";
				Check(!SaveContact(w, orig, stale, false, err), "stale ETag refused by the server");
				Check(err.find("412") != std::string::npos, "conflict reported (HTTP 412)");

				// delete: the stale copy is refused, the current one (fresh ETag) is removed
				Check(!DeleteContact(w, orig, err) && err.find("412") != std::string::npos, "stale delete refused (412)");
				std::vector<VCardContact> fresh;
				FetchAddressBook(w, fresh, err);
				VCardContact now;
				bool listed = false;
				for (size_t i = 0; i < fresh.size() && !listed; i++)
					if (IsTestName(fresh[i].name))
					{
						now = fresh[i];
						listed = true;
					}
				Check(listed, "test contact listed before delete");
				Check(listed && DeleteContact(w, now, err), "delete contact on server (If-Match with ETag)");
				std::vector<VCardContact> gone;
				FetchAddressBook(w, gone, err);
				bool stillThere = false;
				for (size_t i = 0; i < gone.size(); i++)
					if (IsTestName(gone[i].name))
						stillThere = true;
				Check(!stillThere, "deleted contact no longer on the server");
			}
		}
	}

	printf("\n%s (%d failure(s))\n", failures ? "FAILED" : "ALL PASSED", failures);
	return failures ? 1 : 0;
}
