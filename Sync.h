/** \file
	\brief Background thread: fetches the address book every syncIntervalMin and replaces the index
*/
#ifndef SyncH
#define SyncH

#include "Config.h"

#include <windows.h>
#include <string>

class ContactIndex;

class AddressBookSync
{
public:
	AddressBookSync(void);
	~AddressBookSync(void);

	/** \brief First sync starts at once, then every syncIntervalMin */
	bool Start(const Config &cfg, ContactIndex *index);
	/** \brief Stops the thread (waits for a request in progress, at most timeoutSec) */
	void Stop(void);
	bool IsRunning(void) const { return thread != NULL; }

	/** \brief Fetch now (in addition to the timer); no effect if not running (any thread) */
	void SyncNow(void);

	/** \brief "Last sync 12:00:00: 42 contacts." / "Last sync failed: ..." (any thread) */
	std::string StatusText(void);

private:
	AddressBookSync(const AddressBookSync&);
	AddressBookSync& operator=(const AddressBookSync&);

	static DWORD WINAPI ThreadProc(LPVOID param);
	void Run(void);
	void SetStatus(bool ok, unsigned int count, const std::string &error);
	void SetSyncing(bool on);

	Config cfg;
	ContactIndex *index;
	HANDLE thread;
	HANDLE stopEvent;
	HANDLE wakeEvent;		///< auto-reset: "Sync now"
	CRITICAL_SECTION cs;
	bool everRun;
	bool lastOk;
	unsigned int lastCount;
	std::string lastError;
	long long lastTime;
	bool syncing;
};

#endif
