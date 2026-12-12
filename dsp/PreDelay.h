#pragma once
// The input summed to mono and delayed: the pre-delay of the reverb, and of the IR beside it for A/B.
// Another delay is crossfaded to: what was read from one place and now from another is a click.
#include <algorithm>
#include <vector>

#include "../core/Math.h"

namespace reverbatim
{
	class PreDelay
	{
	public:
		void prepare(double _rate, double _maxSec)
		{
			m_rate = _rate;
			m_max = static_cast<size_t>(_maxSec * _rate);
			m_buf.assign(nextPow2(m_max + 1), 0.0f);
			m_fadeLen = std::max<size_t>(1, static_cast<size_t>(0.03 * _rate));
			reset();
		}

		void set(double _sec) { m_target = std::min(static_cast<size_t>(std::max(0.0, _sec) * m_rate), m_max); }

		// there at once: for when nothing plays
		void settle()
		{
			m_delay = m_target;
			m_fadeLeft = 0;
		}

		void reset()
		{
			std::fill(m_buf.begin(), m_buf.end(), 0.0f);
			m_write = 0;
			settle();
		}

		void process(const float* _inL, const float* _inR, float* _out, size_t _n)
		{
			const size_t mask = m_buf.size() - 1;
			for (size_t i = 0; i < _n; ++i, m_write = (m_write + 1) & mask)
			{
				m_buf[m_write] = 0.5f * (_inL[i] + _inR[i]);
				if (!m_fadeLeft && m_delay != m_target)
				{
					m_old = m_delay;
					m_delay = m_target;
					m_fadeLeft = m_fadeLen;
				}
				_out[i] = m_buf[(m_write - m_delay) & mask];
				if (!m_fadeLeft) continue;
				const float left = static_cast<float>(--m_fadeLeft) / static_cast<float>(m_fadeLen);
				_out[i] += left * left * (3 - 2 * left) * (m_buf[(m_write - m_old) & mask] - _out[i]);
			}
		}

	private:
		double m_rate = 48000;
		std::vector<float> m_buf{ 0.0f };
		size_t m_max = 0, m_write = 0;
		size_t m_delay = 0, m_old = 0, m_target = 0;	// samples. One that is set during a fade waits for its end
		size_t m_fadeLen = 1, m_fadeLeft = 0;
	};
}
