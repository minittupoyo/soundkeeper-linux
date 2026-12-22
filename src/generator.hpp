#pragma once

#include "config.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

class Generator
{
public:

	explicit Generator(const StreamConfig& config) : m_config(config) { }

	void SetSampleRate(uint32_t rate) { m_rate = rate; }

	// Fills interleaved float frames. "gains" is the per channel software volume applied
	// downstream, "lsb" is the smallest step of the device format.
	void Render(float* out, size_t frames, size_t channels, std::span<const float> gains, float lsb);

private:

	StreamConfig m_config;
	uint32_t m_rate = 48000;
	uint64_t m_frame = 0;
	uint64_t m_lcg = 1;
	double m_theta = 0;
	double m_brown = 0;
	double m_pink[7] {};

	double NextNoise();
};
