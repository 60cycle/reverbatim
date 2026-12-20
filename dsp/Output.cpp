#include "Output.h"

#include <algorithm>
#include <cmath>

namespace reverbatim
{
	void OutputStage::prepare(double _rate)
	{
		m_rate = _rate;
		m_low.high = false;
		m_high.high = true;
		reset();
	}

	void OutputStage::reset()
	{
		for (auto* c : { &m_low, &m_high })
		{
			const double hz = c->high ? m_target.highCutHz : m_target.lowCutHz;
			c->clear();
			c->hz = hz;
			c->blend = hz > 0 ? 1 : 0;
		}
		m_width = m_target.width;
		m_duckDb = m_target.duckDb;
		m_follower.reset();
		m_gain = 1;
	}

	void OutputStage::Cut::process(double _targetHz, double _glide, double _rate, float* const* _io, size_t _n)
	{
		const bool on = _targetHz > 0;
		if (!on && blend == 0) return;
		if (on)
		{
			if (blend == 0)
			{
				clear();
				hz = _targetHz;
			}
			else hz *= std::pow(_targetHz / hz, _glide);
		}
		const double from = blend;
		blend = towards(blend, on ? 1 : 0, _glide);

		const double g = std::tan(M_PI * std::min(hz, 0.49 * _rate) / _rate), k = M_SQRT2;
		const double a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
		for (size_t c = 0; c < 2; ++c)
			for (size_t i = 0; i < _n; ++i)
			{
				const double x = _io[c][i];
				const double v3 = x - s2[c];
				const double v1 = a1 * s1[c] + a2 * v3;
				const double v2 = s2[c] + a2 * s1[c] + a3 * v3;
				s1[c] = 2 * v1 - s1[c];
				s2[c] = 2 * v2 - s2[c];
				const double y = high ? v2 : x - k * v1 - v2;
				const double b = from + (blend - from) * static_cast<double>(i + 1) / static_cast<double>(_n);
				_io[c][i] = static_cast<float>(x + b * (y - x));
			}
	}

	void OutputStage::processWidth(float* _l, float* _r, size_t _n, double _glide)
	{
		const double from = m_width;
		m_width = towards(m_width, m_target.width, _glide);
		if (from == 1 && m_width == 1) return;
		for (size_t i = 0; i < _n; ++i)
		{
			const double w = from + (m_width - from) * static_cast<double>(i + 1) / static_cast<double>(_n);
			const double mid = 0.5 * (static_cast<double>(_l[i]) + _r[i]), side = 0.5 * (static_cast<double>(_l[i]) - _r[i]) * w;
			_l[i] = static_cast<float>(mid + side);
			_r[i] = static_cast<float>(mid - side);
		}
	}

	void OutputStage::processDuck(const float* _dryL, const float* _dryR, float* _l, float* _r, size_t _n, double _glide)
	{
		m_duckDb = towards(m_duckDb, m_target.duckDb, _glide);
		if (m_duckDb == 0 && m_gain == 1)
		{
			m_follower.reset();
			return;
		}
		const double dip = m_follower.process(_dryL, _dryR, _n, m_target.duckReleaseSec, m_rate);

		const double from = m_gain;
		m_gain = std::pow(10.0, -m_duckDb * dip / 20);
		for (size_t i = 0; i < _n; ++i)
		{
			const float g = static_cast<float>(from + (m_gain - from) * static_cast<double>(i + 1) / static_cast<double>(_n));
			_l[i] *= g;
			_r[i] *= g;
		}
	}

	void OutputStage::process(const float* _dryL, const float* _dryR, float* _wetL, float* _wetR, size_t _n)
	{
		const double full = glide(kGlideSec, m_rate, kControlStep);
		for (size_t off = 0; off < _n; off += kControlStep)
		{
			const size_t n = std::min(kControlStep, _n - off);
			const double gl = n == kControlStep ? full : glide(kGlideSec, m_rate, n);
			float* const io[2] = { _wetL + off, _wetR + off };
			m_low.process(m_target.lowCutHz, gl, m_rate, io, n);
			m_high.process(m_target.highCutHz, gl, m_rate, io, n);
			processWidth(io[0], io[1], n, gl);
			processDuck(_dryL + off, _dryR + off, io[0], io[1], n, gl);
		}
	}
}
