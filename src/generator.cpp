#include "generator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

double Generator::NextNoise()
{
	m_lcg = m_lcg * 6364136223846793005ULL + 1; // LCG from Musl.
	double white = (double((m_lcg >> 32) & 0x7FFFFFFF) / double(0x7FFFFFFFU)) * 2.0 - 1.0;

	if (m_config.type == StreamType::BrownNoise)
	{
		// Brown noise from SoX with a leaky integrator.
		m_brown = std::fmod((m_brown + white / 16) / 1.02, 4);

		// Mirror values into the -1..1 range.
		if (std::fabs(m_brown) <= 1.0) { return m_brown; }
		double sign = (m_brown < 0.0) ? -1.0 : 1.0;
		double value = std::fabs(m_brown);
		return ((value <= 3.0) ? (2.0 - value) : (value - 4.0)) * sign;
	}

	if (m_config.type == StreamType::PinkNoise)
	{
		// Paul Kellet's method.
		double* s = m_pink;
		s[0] = 0.99886 * s[0] + white * 0.0555179;
		s[1] = 0.99332 * s[1] + white * 0.0750759;
		s[2] = 0.96900 * s[2] + white * 0.1538520;
		s[3] = 0.86650 * s[3] + white * 0.3104856;
		s[4] = 0.55000 * s[4] + white * 0.5329522;
		s[5] = -0.7616 * s[5] - white * 0.0168980;
		double value = s[0] + s[1] + s[2] + s[3] + s[4] + s[5] + s[6] + white * 0.5362;
		s[6] = white * 0.115926;
		return value * 0.11;
	}

	return white;
}

void Generator::Render(float* out, size_t frames, size_t channels, std::span<const float> gains, float lsb)
{
	std::fill_n(out, frames * channels, 0.0f);

	if (m_config.type == StreamType::None || m_config.type == StreamType::Zero) { return; }

	uint64_t play = static_cast<uint64_t>(m_config.play_seconds * m_rate);
	uint64_t wait = static_cast<uint64_t>(m_config.wait_seconds * m_rate);
	uint64_t fade = static_cast<uint64_t>(m_config.fade_seconds * m_rate);

	if (!wait && !fade) { play = 0; }
	else if (!play) { wait = 0; }
	if (play) { fade = std::min(fade, play / 2); }

	uint64_t period = play + wait;

	auto advance = [&]
	{
		m_frame++;
		if (period) { m_frame %= period; }
	};

	if (m_config.type == StreamType::Fluctuate)
	{
		if (m_config.frequency <= 0) { return; }
		uint64_t once = std::max<uint64_t>(static_cast<uint64_t>(m_rate / m_config.frequency), 2);

		for (size_t i = 0; i < frames; i++, out += channels, advance())
		{
			if ((period && m_frame >= play) || m_frame % once != 0) { continue; }

			float value = ((m_frame / once) & 1) ? -lsb : lsb;
			for (size_t c = 0; c < channels; c++)
			{
				float gain = c < gains.size() ? gains[c] : 1.0f;
				if (gain > 0) { out[c] = std::clamp(value / gain, -1.0f, 1.0f); }
			}
		}
		return;
	}

	bool is_sine = m_config.type == StreamType::Sine;
	if (m_config.amplitude <= 0 || (is_sine && m_config.frequency <= 0)) { return; }

	double theta_step = std::min(m_config.frequency, m_rate / 2.0) * (std::numbers::pi * 2) / m_rate;

	for (size_t i = 0; i < frames; i++, out += channels, advance())
	{
		double amplitude = m_config.amplitude;

		if (m_frame < fade)
		{
			amplitude *= std::pow(double(m_frame) / fade, 2);
		}
		else if (period)
		{
			if (m_frame >= play) { amplitude = 0; }
			else if (m_frame >= play - fade) { amplitude *= std::pow(double(play - m_frame) / fade, 2); }
		}

		if (!amplitude) { continue; }

		double value;
		if (is_sine)
		{
			value = std::sin(m_theta);
			m_theta += theta_step;
		}
		else
		{
			value = NextNoise();
		}

		std::fill_n(out, channels, static_cast<float>(value * amplitude));
	}
}
