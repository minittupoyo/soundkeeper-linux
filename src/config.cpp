#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

static StreamConfig StreamDefaults(StreamType type)
{
	StreamConfig cfg { type, 0, 0, 0, 0, 0 };

	switch (type)
	{
		case StreamType::Fluctuate:
			cfg.frequency = 50.0;
			break;
		case StreamType::Sine:
			cfg.frequency = 1.0;
			[[fallthrough]];
		case StreamType::WhiteNoise:
		case StreamType::BrownNoise:
		case StreamType::PinkNoise:
			cfg.amplitude = 0.01;
			cfg.fade_seconds = 0.1;
			break;
		default:
			break;
	}

	return cfg;
}

static StreamConfig ParseStreamArgs(StreamType type, const char* p)
{
	StreamConfig cfg = StreamDefaults(type);

	while (*p)
	{
		if (*p == ' ' || *p == '\t' || *p == '-') { p++; continue; }
		if (!strchr("falwt", *p)) { break; }

		char key = *p++;
		while (*p == ' ' || *p == '\t' || *p == '=') { p++; }
		if (*p < '0' || '9' < *p) { break; }

		char* end = nullptr;
		double value = strtod(p, &end);
		p = end;

		switch (key)
		{
			case 'f': cfg.frequency = std::min(value, 96000.0); break;
			case 'a': cfg.amplitude = std::min(value / 100.0, 1.0); break;
			case 'l': cfg.play_seconds = value; break;
			case 'w': cfg.wait_seconds = value; break;
			case 't': cfg.fade_seconds = value; break;
		}
	}

	return cfg;
}

void Config::Parse(std::string text)
{
	for (char& c : text) { c = std::tolower(static_cast<unsigned char>(c)); }
	const char* buf = text.c_str();
	auto has = [&](const char* word) { return strstr(buf, word) != nullptr; };

	if (has("all"))     { device = DeviceType::All; }
	if (has("marked"))  { device = DeviceType::Marked; }
	if (has("analog"))  { device = DeviceType::Analog; }
	if (has("digital")) { device = DeviceType::Digital; }
	if (has("kill"))    { device = DeviceType::None; }
	if (has("remote"))  { allow_remote = true; }

	if (has("nosleep"))
	{
		sleep_with_display = sleep_with_lock = false;
	}
	else if (has("sleepy"))
	{
		sleep_with_display = sleep_with_lock = true;
	}
	else if (const char* p = strstr(buf, "sleep"))
	{
		for (p += 5; *p; p++)
		{
			if (*p == 'd') { sleep_with_display = true; }
			else if (*p == 'l') { sleep_with_lock = true; }
			else if (!strchr(" \t-=", *p)) { break; }
		}
	}

	if (has("openonly")) { stream = StreamDefaults(StreamType::None); }
	else if (has("zero") || has("null")) { stream = StreamDefaults(StreamType::Zero); }
	else if (const char* p = strstr(buf, "fluctuate")) { stream = ParseStreamArgs(StreamType::Fluctuate, p + 9); }
	else if (const char* p = strstr(buf, "sine")) { stream = ParseStreamArgs(StreamType::Sine, p + 4); }
	else if (const char* p = strstr(buf, "white")) { stream = ParseStreamArgs(StreamType::WhiteNoise, p + 5); }
	else if (const char* p = strstr(buf, "brown")) { stream = ParseStreamArgs(StreamType::BrownNoise, p + 5); }
	else if (const char* p = strstr(buf, "pink")) { stream = ParseStreamArgs(StreamType::PinkNoise, p + 4); }
}
