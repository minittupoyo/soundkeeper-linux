#include "config.hpp"
#include "keeper.hpp"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/file.h>
#include <unistd.h>

static const char* const HELP = R"(Usage: soundkeeper [settings...]

Devices: primary (default), all, digital, analog, marked
Streams: fluctuate (default), openonly, zero, sine, white, brown, pink
Parameters: -f Hz, -a percent, -l seconds, -w seconds, -t seconds
Sleep: sleepd (display off), sleepl (session locked), sleepy (both), nosleep
Other: remote, kill, --verbose, --help, --version
)";

// Stops the previous instance and holds the lock until the process exits.
static bool AcquireInstanceLock()
{
	const char* dir = getenv("XDG_RUNTIME_DIR");
	std::string path = dir ? std::string(dir) + "/soundkeeper.lock" : "/tmp/soundkeeper-" + std::to_string(getuid()) + ".lock";

	int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (fd < 0) { perror(path.c_str()); return false; }

	if (flock(fd, LOCK_EX | LOCK_NB) != 0)
	{
		char buffer[32] {};
		pid_t pid = pread(fd, buffer, sizeof(buffer) - 1, 0) > 0 ? atoi(buffer) : 0;
		if (pid > 0) { kill(pid, SIGTERM); }

		for (int i = 0; flock(fd, LOCK_EX | LOCK_NB) != 0; i++)
		{
			if (i == 200) { fputs("Unable to stop another instance.\n", stderr); return false; }
			usleep(10000);
		}
	}

	std::string pid = std::to_string(getpid());
	return ftruncate(fd, 0) == 0 && pwrite(fd, pid.data(), pid.size(), 0) == ssize_t(pid.size());
}

int main(int argc, char** argv)
{
	bool verbose = false;
	std::string args;

	for (int i = 1; i < argc; i++)
	{
		if (!strcmp(argv[i], "--help")) { fputs(HELP, stdout); return 0; }
		if (!strcmp(argv[i], "--version")) { puts("Sound Keeper for Linux " VERSION); return 0; }
		if (!strcmp(argv[i], "--verbose")) { verbose = true; continue; }
		args += argv[i];
		args += ' ';
	}

	Config config;

	// Defaults can be set by the executable file name.
	if (argc > 0)
	{
		const char* slash = strrchr(argv[0], '/');
		config.Parse(slash ? slash + 1 : argv[0]);
	}
	config.Parse(args);

	if (!AcquireInstanceLock()) { return 1; }
	if (config.device == DeviceType::None) { return 0; }

	return RunKeeper(config, verbose);
}
