#pragma once
// How much the input plays, 0 .. 1: what ducking goes by. Amount (the output stage) and Shorten (the network) each
// run one of their own, over the same input with the same release, so they move as one.
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace reverbatim
{
	constexpr size_t kControlStep = 16;	// samples between two looks at the controls
	constexpr double kGlideSec = 0.015;

	inline double glide(double _seconds, double _rate, size_t _n) { return 1 - std::exp(-static_cast<double>(_n) / (_seconds * _rate)); }

	// one step to the target, and onto it once there: "off" is then really off
	inline double towards(double _v, double _target, double _glide)
	{
		const double v = _v + _glide * (_target - _v);
		return std::abs(v - _target) < 1e-4 ? _target : v;
	}

	class Follower
	{
	public:
		void reset() { m_power = m_dip = 0; }
		double value() const { return m_dip; }

		// _releaseSec: until 90% of it is gone
		double process(const float* _l, const float* _r, size_t _n, double _releaseSec, double _rate)
		{
			double p = 0;
			for (size_t i = 0; i < _n; ++i) p += 0.5 * (static_cast<double>(_l[i]) * _l[i] + static_cast<double>(_r[i]) * _r[i]);
			m_power += glide(kLevelSec, _rate, _n) * (p / static_cast<double>(_n) - m_power);
			const double db = 10 * std::log10(m_power + 1e-20);
			const double want = std::clamp((db - kFromDb) / (kFullDb - kFromDb), 0.0, 1.0);
			const double sec = want > m_dip ? kAttackSec : std::max(0.01, _releaseSec) / std::log(10.0);
			m_dip = towards(m_dip, want, glide(sec, _rate, _n));
			return m_dip;
		}

	private:
		static constexpr double kLevelSec = 0.005, kAttackSec = 0.01;
		static constexpr double kFromDb = -45, kFullDb = -25;	// the input's level (RMS) where it starts, and where it is all there

		double m_power = 0, m_dip = 0;
	};
}
