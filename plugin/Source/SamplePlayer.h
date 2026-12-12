#pragma once
// A sample that comes with Reverbatim (FitLibrary::sample), in place of the input: for the introduction, and to try the reverb without a track.
// Switched on the message thread, played on the audio thread. Never saved, and the processor leaves it out of offline renders.

#include <algorithm>
#include <array>
#include <atomic>
#include <utility>

#include <juce_audio_basics/juce_audio_basics.h>

#include "FitLibrary.h"

class SamplePlayer
{
public:
	// message thread
	void setPlaying(bool _on)
	{
		if (_on && !m_sample.load()) choose(m_chosen);
		m_on = _on && m_sample.load();
	}
	bool playing() const { return m_on.load(); }
	// also while it plays: the next one then starts from its beginning
	void choose(int _which)
	{
		const int which = juce::jlimit(0, FitLibrary::g_samples - 1, _which);
		const auto& s = FitLibrary::sample(which);
		if (s.frames() == 0) return;
		m_chosen = which;
		m_sample = &s;
	}
	int chosen() const { return m_chosen; }
	// goes up while it is heard: standing still, it is on but the host runs no audio
	juce::uint32 blocks() const { return m_blocks.load(std::memory_order_relaxed); }

	// while the audio is stopped
	void prepare(double _rate)
	{
		m_rate = _rate;
		m_fade.reset(_rate, g_fadeSec);
		m_fade.setCurrentAndTargetValue(0.0f);
		m_level.reset(_rate, g_fadeSec);
		m_runs = m_inside = false;
	}

	// audio thread: the input fades over to the sample, or back. Off, it is not touched
	void process(float* _l, float* _r, int _n)
	{
		const bool on = m_on.load();
		m_fade.setTargetValue(on ? 1.0f : 0.0f);
		if (!on && !m_fade.isSmoothing()) { m_runs = false; return; }
		const auto* const wanted = m_sample.load();
		if (!m_runs)
		{
			start(wanted);
			m_level.setCurrentAndTargetValue(1.0f);
			m_runs = true;
		}
		m_inside = true;
		m_blocks.store(m_blocks.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
		for (int off = 0; off < _n; off += static_cast<int>(m_buf.size()))
		{
			const int len = std::min(static_cast<int>(m_buf.size()), _n - off);
			// another one was chosen: this one fades out first
			if (m_now != wanted && !m_level.isSmoothing() && m_level.getTargetValue() == 0) start(wanted);
			m_level.setTargetValue(m_now == wanted ? 1.0f : 0.0f);
			const auto& x = m_now->channels[0];
			const double rate = m_now->rate;
			const int size = static_cast<int>(x.size());
			m_pos = (m_pos + m_interpolator.process(rate / m_rate, x.data() + m_pos, m_buf.data(), len, size - m_pos, size)) % size;
			for (int i = 0; i < len; ++i)
			{
				const float a = m_fade.getNextValue(), s = a * m_level.getNextValue() * m_buf[static_cast<size_t>(i)];
				_l[off + i] = (1 - a) * _l[off + i] + s;
				_r[off + i] = (1 - a) * _r[off + i] + s;
			}
		}
	}

	// audio thread: has it played since the last time this was asked, so that its tail may still be in the reverb?
	bool takeInside() { return std::exchange(m_inside, false); }

private:
	static constexpr double g_fadeSec = 0.02;

	void start(const reverbatim::wav::Audio* _sample)
	{
		// from just before its end, where it is silent: the fade is over when the first note comes
		m_now = _sample;
		m_pos = static_cast<int>(_sample->frames()) - juce::roundToInt(1.5 * g_fadeSec * _sample->rate);
		m_interpolator.reset();
	}

	int m_chosen = 0;
	std::atomic<bool> m_on{ false };
	std::atomic<const reverbatim::wav::Audio*> m_sample{ nullptr };	// set before m_on, and never taken away
	std::atomic<juce::uint32> m_blocks{ 0 };

	double m_rate = 48000;
	const reverbatim::wav::Audio* m_now = nullptr;	// the one that plays
	juce::SmoothedValue<float> m_fade;	// 0 the input, 1 the sample
	juce::SmoothedValue<float> m_level;	// of the one that plays: down and up again when another is chosen
	juce::LagrangeInterpolator m_interpolator;
	int m_pos = 0;
	bool m_runs = false, m_inside = false;
	std::array<float, 256> m_buf{};
};
