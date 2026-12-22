#pragma once

#include "config.hpp"

// Runs until SIGINT or SIGTERM. Returns the process exit code.
int RunKeeper(const Config& config, bool verbose);
