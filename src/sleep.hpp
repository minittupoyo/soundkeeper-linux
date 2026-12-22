#pragma once

struct sd_bus;

// True when all connected displays are turned off.
bool IsDisplayOff();

// Reads LockedHint of the user's graphical session from logind.
class SessionLock
{
public:

	SessionLock();
	~SessionLock();
	SessionLock(const SessionLock&) = delete;
	SessionLock& operator=(const SessionLock&) = delete;

	bool IsLocked();

private:

	sd_bus* m_bus = nullptr;
	char* m_path = nullptr;
};
