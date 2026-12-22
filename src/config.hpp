#pragma once

#include <string>

enum class DeviceType { None, Primary, Marked, Digital, Analog, All };
enum class StreamType { None, Zero, Fluctuate, Sine, WhiteNoise, BrownNoise, PinkNoise };

struct StreamConfig
{
	StreamType type = StreamType::Fluctuate;
	double frequency = 50.0;
	double amplitude = 0.0;
	double play_seconds = 0.0;
	double wait_seconds = 0.0;
	double fade_seconds = 0.0;
};

struct Config
{
	DeviceType device = DeviceType::Primary;
	StreamConfig stream;
	bool allow_remote = false;
	bool sleep_with_display = false;
	bool sleep_with_lock = false;

	// Accepts the same setting strings as the Windows version.
	void Parse(std::string text);
};
