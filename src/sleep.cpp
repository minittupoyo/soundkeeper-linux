#include "sleep.hpp"

#include <systemd/sd-bus.h>
#include <systemd/sd-login.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

static std::string ReadLine(const std::filesystem::path& path)
{
	std::ifstream file(path);
	std::string line;
	std::getline(file, line);
	return line;
}

bool IsDisplayOff()
{
	bool has_connected = false;
	std::error_code error;

	for (const auto& entry : std::filesystem::directory_iterator("/sys/class/drm", error))
	{
		if (ReadLine(entry.path() / "status") != "connected") { continue; }
		if (ReadLine(entry.path() / "dpms") == "On") { return false; }
		has_connected = true;
	}

	return has_connected;
}

SessionLock::SessionLock()
{
	char* session = nullptr;
	if (sd_uid_get_display(getuid(), &session) < 0) { return; }

	if (sd_bus_open_system(&m_bus) >= 0)
	{
		sd_bus_path_encode("/org/freedesktop/login1/session", session, &m_path);
	}
	free(session);
}

SessionLock::~SessionLock()
{
	free(m_path);
	sd_bus_flush_close_unref(m_bus);
}

bool SessionLock::IsLocked()
{
	if (!m_path) { return false; }

	int locked = 0;
	int result = sd_bus_get_property_trivial(m_bus, "org.freedesktop.login1", m_path,
		"org.freedesktop.login1.Session", "LockedHint", nullptr, 'b', &locked);

	return result >= 0 && locked;
}
