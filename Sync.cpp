#include "Sync.h"

#include "CardDav.h"
#include "Host.h"
#include "Index.h"

#include <ctime>
#include <cstdio>
#include <vector>

AddressBookSync::AddressBookSync(void)
	: index(NULL), thread(NULL), stopEvent(NULL), wakeEvent(NULL), everRun(false), lastOk(false), lastCount(0), lastTime(0), syncing(false)
{
	InitializeCriticalSection(&cs);
}

AddressBookSync::~AddressBookSync(void)
{
	Stop();
	DeleteCriticalSection(&cs);
}

bool AddressBookSync::Start(const Config &c, ContactIndex *idx)
{
	Stop();
	cfg = c;
	index = idx;
	SetSyncing(true);		// first fetch starts at once
	stopEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
	wakeEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
	if (!stopEvent || !wakeEvent)
	{
		Stop();
		return false;
	}
	thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
	if (!thread)
	{
		CloseHandle(stopEvent);
		stopEvent = NULL;
		return false;
	}
	return true;
}

void AddressBookSync::Stop(void)
{
	if (thread)
	{
		SetEvent(stopEvent);
		// a request in progress is aborted instead of waited for (until its timeout)
		do
			AbortRequests();
		while (WaitForSingleObject(thread, 200) == WAIT_TIMEOUT);
		CloseHandle(thread);
		thread = NULL;
	}
	if (stopEvent)
	{
		CloseHandle(stopEvent);
		stopEvent = NULL;
	}
	if (wakeEvent)
	{
		CloseHandle(wakeEvent);
		wakeEvent = NULL;
	}
}

void AddressBookSync::SyncNow(void)
{
	if (thread && wakeEvent)
	{
		SetSyncing(true);		// shown at once, the thread may need a moment to wake up
		SetEvent(wakeEvent);
	}
}

DWORD WINAPI AddressBookSync::ThreadProc(LPVOID param)
{
	static_cast<AddressBookSync*>(param)->Run();
	return 0;
}

void AddressBookSync::Run(void)
{
	for (;;)
	{
		SetSyncing(true);
		std::vector<VCardContact> contacts;
		std::string error;
		if (FetchAddressBook(cfg, contacts, error))
		{
			index->Replace(contacts);
			SetStatus(true, static_cast<unsigned int>(contacts.size()), std::string());
			HostLog("synced %u contacts", static_cast<unsigned int>(contacts.size()));
		}
		else
		{
			SetStatus(false, 0, error);
			HostLog("sync failed: %s", error.c_str());
		}

		unsigned int minutes = cfg.syncIntervalMin ? cfg.syncIntervalMin : 60;
		if (minutes > Config::MAX_INTERVAL_MIN)
			minutes = Config::MAX_INTERVAL_MIN;
		const DWORD waitMs = minutes * 60000u;
		const HANDLE events[2] = { stopEvent, wakeEvent };
		if (WaitForMultipleObjects(2, events, FALSE, waitMs) == WAIT_OBJECT_0)
			break;	// stop requested (WAIT_OBJECT_0 + 1: "Sync now", WAIT_TIMEOUT: interval)
	}
}

void AddressBookSync::SetSyncing(bool on)
{
	EnterCriticalSection(&cs);
	syncing = on;
	LeaveCriticalSection(&cs);
}

void AddressBookSync::SetStatus(bool ok, unsigned int count, const std::string &error)
{
	EnterCriticalSection(&cs);
	syncing = false;
	everRun = true;
	lastOk = ok;
	lastCount = count;
	lastError = error;
	lastTime = static_cast<long long>(time(NULL));
	LeaveCriticalSection(&cs);
}

std::string AddressBookSync::StatusText(void)
{
	EnterCriticalSection(&cs);
	std::string s;
	if (syncing)
	{
		s = "Syncing...";
	}
	else if (!everRun)
	{
		s = "No sync yet.";
	}
	else if (lastOk)
	{
		const time_t t = static_cast<time_t>(lastTime);
		const struct tm *tm = localtime(&t);
		char tmBuf[16] = "";
		if (tm)
			strftime(tmBuf, sizeof(tmBuf), "%H:%M:%S", tm);
		char buf[128];
		snprintf(buf, sizeof(buf), "Last sync %s: %u contacts.", tmBuf, lastCount);
		s = buf;
	}
	else
	{
		s = "Last sync failed: " + lastError;
	}
	LeaveCriticalSection(&cs);
	return s;
}
