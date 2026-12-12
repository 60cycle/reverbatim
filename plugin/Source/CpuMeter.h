#pragma once
// What the plugin costs: the time its audio callback takes against the time the audio lasts, so 100 % is one whole core
// whatever the block size and the rate. The audio thread adds up both; a reader takes the average since it last asked.

#include <atomic>
#include <optional>

#include <juce_core/juce_core.h>

class CpuMeter
{
public:
	// around one audio callback, however it returns
	class Scope
	{
	public:
		Scope(CpuMeter& _m, double _audioSec) : m_meter(_m), m_audioSec(_audioSec), m_start(juce::Time::getHighResolutionTicks()) {}
		~Scope()
		{
			// one writer: no need for an atomic add
			const double busy = juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - m_start);
			m_meter.m_busySec.store(m_meter.m_busySec.load(std::memory_order_relaxed) + busy, std::memory_order_relaxed);
			m_meter.m_audioSec.store(m_meter.m_audioSec.load(std::memory_order_relaxed) + m_audioSec, std::memory_order_relaxed);
		}

	private:
		CpuMeter& m_meter;
		const double m_audioSec;
		const juce::int64 m_start;

		JUCE_DECLARE_NON_COPYABLE(Scope)
	};

	// one per display: each keeps its own place
	class Reader
	{
	public:
		explicit Reader(const CpuMeter& _m) : m_meter(_m), m_busySec(_m.m_busySec.load()), m_audioSec(_m.m_audioSec.load()) {}

		// percent of one core since the last call, nothing when no audio ran
		std::optional<double> percent()
		{
			const double busy = m_meter.m_busySec.load(), audio = m_meter.m_audioSec.load();
			const double b = busy - m_busySec, a = audio - m_audioSec;
			m_busySec = busy;
			m_audioSec = audio;
			if (a <= 0) return {};
			return 100 * b / a;
		}

		// for a timer: the text to show, renewed twice a second so that it can be read. "-" when no audio runs
		const juce::String& text()
		{
			const auto now = juce::Time::getMillisecondCounter();
			if (now - m_textAtMs >= 500)
			{
				m_textAtMs = now;
				const auto p = percent();
				m_text = p ? format(*p) : juce::String("-");
			}
			return m_text;
		}

	private:
		const CpuMeter& m_meter;
		double m_busySec, m_audioSec;
		juce::uint32 m_textAtMs = juce::Time::getMillisecondCounter();
		juce::String m_text{ "-" };
	};

	// two significant digits: 12 %, 1.2 %, 0.12 %
	static juce::String format(double _percent)
	{
		int decimals = 0;
		for (double below = 9.95; _percent < below && decimals < 4; below /= 10) ++decimals;
		// juce::String(x, 0) does not mean no decimals
		return (decimals ? juce::String(_percent, decimals) : juce::String(juce::roundToInt(_percent))) + " %";
	}

private:
	std::atomic<double> m_busySec{ 0 }, m_audioSec{ 0 };
};
