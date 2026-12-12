#include "Fdn.h"

#include <algorithm>
#include <cmath>

#include "../core/Math.h"
#include "../core/Simd.h"

namespace reverbatim
{
	namespace
	{
		constexpr double kDiffuserMs[kDiffusers] = { 1.13, 1.71, 2.89, 4.27 };
		constexpr double kDiffuserGain = 0.62;
		// fixed sign patterns: input and output vectors that do not line up with the Hadamard rows
		constexpr double kSignB[kLines] = { 1, -1, 1, 1, -1, 1, -1, -1, 1, 1, -1, 1, 1, -1, -1, 1 };
		constexpr double kSignC[kLines] = { 1, 1, -1, 1, -1, -1, 1, -1, 1, -1, -1, -1, 1, 1, 1, -1 };

		constexpr double kMostCorrelation = 0.98;	// 20 dB between the sum and the difference

		constexpr double kFadeSec = 0.03;	// to another length of the lines, and to other filters
		constexpr double kDepthSlew = 0.02;	// samples per sample: how far a line bends in pitch while Depth is turned
		constexpr double kShimmerFadeSec = 0.05;
		constexpr double kGrainSec = 0.05;
		constexpr int kClimbLines[] = { 1, 6, 12, 15 };	// of middling length, two on each side of the outputs' sum and difference
		constexpr size_t kReach = 3;	// of the half-band filter, to either side
		constexpr double kMakeUpHz = 150;	// Shimmer keeps the level from here up

		// what brings a line, partly an octave up, back to its level, less one. 3/4: the mean power of two taps that fade into each other
		double makeUp(double _blend) { return 1 / std::sqrt((1 - _blend) * (1 - _blend) + 0.75 * _blend * _blend) - 1; }

		bool isPrime(long _n)
		{
			if (_n < 2) return false;
			for (long d = 2; d * d <= _n; ++d)
				if (_n % d == 0) return false;
			return true;
		}

		// what is read at twice the speed must not have anything above half the band: it would fold back down.
		// Maximally flat, so it is nowhere above 1
		double halfBand(const float* _buf, size_t _at, size_t _mask)
		{
			auto x = [=](size_t _i) { return static_cast<double>(_buf[_i & _mask]); };
			return 0.5 * x(_at) + 0.28125 * (x(_at - 1) + x(_at + 1)) - 0.03125 * (x(_at - 3) + x(_at + 3));
		}

		// one frame: the lines summed into the two outputs, then mixed (Hadamard) and the input added, to go back into them
		void mixLines(double* _v, double _in, double& _o1, double& _o2)
		{
			constexpr int kPairs = kLines / 2;
			Double2 p[kPairs], sum = Double2::both(0);
			for (int i = 0; i < kPairs; ++i)
			{
				const Double2 x = Double2::load(_v + 2 * i);
				sum = sum + Double2::load(kSignC + 2 * i) * x;
				p[i] = x.sumAndDifference();
			}
			for (int h = 1; h < kPairs; h *= 2)
				for (int i = 0; i < kPairs; i += 2 * h)
					for (int j = i; j < i + h; ++j)
					{
						const Double2 a = p[j], b = p[j + h];
						p[j] = a + b;
						p[j + h] = a - b;
					}
			const Double2 scale = Double2::both(0.25), in = Double2::both(_in);	// 1/sqrt(16): orthogonal
			for (int i = 0; i < kPairs; ++i) (scale * p[i] + Double2::load(kSignB + 2 * i) * in).store(_v + 2 * i);

			// the even lines plus the odd ones, and minus them: orthogonal, so the outputs are uncorrelated
			double out[2];
			(scale * sum.sumAndDifference()).store(out);
			_o1 = out[0];
			_o2 = out[1];
		}
	}

	BandArray effectiveT60(const FdnDesign& _d, const Controls& _c)
	{
		BandArray t60{};
		for (int k = 0; k < kBands; ++k)
		{
			const double octaves = std::log2(bandHz(k) / 1000.0);	// from 1 kHz, where only Decay acts
			const double low = std::pow(_c.lowDecay, std::clamp(-octaves / 3, 0.0, 1.0));
			const double high = std::pow(1.0 - _c.damping, std::max(0.0, octaves));
			t60[k] = std::max(0.01, _d.t60[k] * _c.decay * low * high);
		}
		return t60;
	}

	double longestT60(const FdnDesign& _d, const Controls& _c)
	{
		double longest = 0;
		for (double v : effectiveT60(_d, _c)) longest = std::max(longest, v);
		return longest;
	}

	FdnRuntime designFdn(const FdnDesign& _d, const Controls& _c, double _rate)
	{
		FdnRuntime rt;
		rt.rate = _rate;
		rt.modDepth = _c.modDepthMs * 0.001 * _rate;
		rt.modRate = _c.modRateHz;
		rt.shimmer = _c.shimmer;
		rt.hold = _c.freeze;
		rt.cosT = std::cos(_d.theta);
		rt.sinT = std::sin(_d.theta);

		// distinct prime lengths: no two lines share a period
		std::vector<long> used;
		for (int i = 0; i < kLines; ++i)
		{
			const double sec = _d.delaySec[static_cast<size_t>(i) % _d.delaySec.size()] * _c.size;
			long n = std::max(8L, std::lround(std::min(sec, kMaxDelaySec) * _rate));
			for (long off = 0;; ++off)
			{
				if (isPrime(n + off) && std::find(used.begin(), used.end(), n + off) == used.end()) { n += off; break; }
				if (n - off > 8 && isPrime(n - off) && std::find(used.begin(), used.end(), n - off) == used.end()) { n -= off; break; }
			}
			used.push_back(n);
			rt.delay[i] = static_cast<double>(n);
		}

		const BandArray t60 = effectiveT60(_d, _c);
		rt.t60 = t60[kBand1k];
		for (int i = 0; i < kLines; ++i)
		{
			BandArray att{};
			for (int k = 0; k < kBands; ++k) att[k] = -60.0 * rt.delay[i] / (t60[k] * _rate);
			rt.atten[i] = designGeq(att, _rate, true);
		}
		for (int c = 0; c < 2; ++c) rt.tone[c] = designGeq(_d.toneCentresHz(), _d.toneDb[c], _rate);

		// The outputs' sum and difference are as uncorrelated as they are. Powers a and b of them, a + b = 1, added for the one side
		// and subtracted for the other, leave the sides at their level and a correlation of a - b, whatever the filters do to the phase
		rt.perOctave = _d.correlation.size() == kBands;
		if (rt.perOctave)
			for (int side = 0; side < 2; ++side)
			{
				BandArray db{};
				for (int k = 0; k < kBands; ++k)
				{
					const double r = std::clamp(_d.correlation[k], -kMostCorrelation, kMostCorrelation);
					db[k] = 10 * std::log10((side ? 1 - r : 1 + r) / 2);
				}
				rt.width[side] = designGeq(db, _rate);
			}
		return rt;
	}

	void Fdn::prepare(double _rate)
	{
		const size_t maxLen = static_cast<size_t>(kMaxDelaySec * _rate * 1.1) + static_cast<size_t>(0.01 * _rate) + 8;	// the rest is for Depth, or for a grain
		const size_t size = nextPow2(maxLen);
		m_mask = size - 1;
		for (auto& b : m_buf) b.assign(size, 0.0f);
		for (int d = 0; d < kDiffusers; ++d)
		{
			m_diff[d].len = std::max<size_t>(1, static_cast<size_t>(kDiffuserMs[d] * 0.001 * _rate));
			m_diff[d].buf.assign(m_diff[d].len, 0.0);
			m_diff[d].pos = 0;
		}
		m_window.resize(8 * static_cast<size_t>(kGrainSec * _rate / 8));	// in eighths: the taps of the four lines lie evenly across it
		for (size_t i = 0; i < m_window.size(); ++i) m_window[i] = 0.5 - 0.5 * std::cos(2 * M_PI * static_cast<double>(i) / static_cast<double>(m_window.size()));
		reset();
	}

	void Fdn::reset()
	{
		for (auto& b : m_buf) std::fill(b.begin(), b.end(), 0.0f);
		for (auto& d : m_diff) { std::fill(d.buf.begin(), d.buf.end(), 0.0); d.pos = 0; }
		m_atten.reset();
		m_tone.reset();
		m_width.reset();
		m_apPrev.fill(0.0);
		for (int i = 0; i < kLines; ++i)
		{
			m_sin[i] = std::sin(2 * M_PI * i / kLines);
			m_cos[i] = std::cos(2 * M_PI * i / kLines);
		}
		const size_t grain = m_window.size();
		for (size_t j = 0; j < kShimmerLines; ++j) m_climb[j] = { { j * grain / 8, j * grain / 8 + grain / 2 } };
		m_lossTarget = 0;
		m_write = 0;
		settle();
	}

	void Fdn::settle()
	{
		m_atten.settle();
		m_tone.settle();
		m_width.settle();
		m_delay = m_delayTarget;
		m_fadeLeft = 0;
		m_modDepth = m_depthTarget;
		m_hold.fill(m_holding ? 1.0 : 0.0);
		m_shimmer = m_shimmerTarget;
		for (size_t j = 0; j < kShimmerLines; ++j)
		{
			m_climb[j].delay.fill(static_cast<size_t>(m_delay[kClimbLines[j]]));
			m_climb[j].blend = m_holding ? 0 : m_shimmer;
			m_climb[j].makeUp = makeUp(m_climb[j].blend);
		}
		m_loss = m_lossTarget;
		if (m_loss == 0) m_lossGain.fill(1.0);
		updateBlock();
	}

	void Fdn::setDesign(const FdnRuntime& _rt)
	{
		m_rate = _rt.rate;
		m_fadeLen = std::max<size_t>(1, static_cast<size_t>(kFadeSec * _rt.rate));
		m_delayTarget = _rt.delay;
		m_atten.setCoefficients(_rt.atten, m_fadeLen);
		m_tone.setCoefficients(_rt.tone, m_fadeLen);
		m_perOctave = _rt.perOctave;
		if (m_perOctave) m_width.setCoefficients(_rt.width, m_fadeLen);
		m_cosT = _rt.cosT;
		m_sinT = _rt.sinT;
		m_depthTarget = std::min(_rt.modDepth, 0.009 * _rt.rate);
		m_shimmerTarget = _rt.shimmer;
		m_shifted = _rt.shifted;
		m_t60 = _rt.t60;
		m_holding = _rt.hold;
		for (int i = 0; i < kLines; ++i)
		{
			const double turn = 2 * M_PI * _rt.modRate * (0.8 + 0.4 * i / (kLines - 1)) / _rt.rate;
			m_turnSin[i] = std::sin(turn);
			m_turnCos[i] = std::cos(turn);
		}
		if (m_delay[0] == 0) settle();	// the first: there is nothing to glide from
		else updateBlock();
	}

	void Fdn::updateBlock()
	{
		// nothing that goes into a line in a block comes out of one in the same block (2: the interpolation's reach)
		double shortest = *std::min_element(m_delay.begin(), m_delay.end());
		if (m_fadeLeft) shortest = std::min(shortest, *std::min_element(m_delayOld.begin(), m_delayOld.end()));
		for (const auto& c : m_climb) shortest = std::min(shortest, static_cast<double>(std::min(c.delay[0], c.delay[1])));
		shortest -= std::max(m_modDepth, m_depthTarget) + 2;
		m_block = static_cast<size_t>(std::clamp(shortest, 1.0, static_cast<double>(kBlock)));
	}

	void Fdn::startFade()
	{
		if (m_fadeLeft || m_delay == m_delayTarget) return;
		m_delayOld = m_delay;
		m_apOld = m_apPrev;
		m_delay = m_delayTarget;
		m_fadeLeft = m_fadeLen;
		updateBlock();
	}

	void Fdn::process(const float* _in, float* _outL, float* _outR, size_t _n)
	{
		for (size_t off = 0; off < _n;)
		{
			startFade();
			const size_t n = std::min(m_block, _n - off);
			m_loss += (m_lossTarget - m_loss) * static_cast<double>(n) / static_cast<double>(_n - off);
			processBlock(_in + off, _outL + off, _outR + off, n);
			off += n;
		}
	}

	void Fdn::readLines(const Lanes& _delay, double* _x, size_t _n) const
	{
		for (int i = 0; i < kLines; ++i)
		{
			const float* buf = m_buf[i].data();
			const size_t from = m_write - static_cast<size_t>(_delay[i]);
			for (size_t s = 0; s < _n; ++s) _x[s * kLines + i] = buf[(from + s) & m_mask];
		}
	}

	void Fdn::readLinesModulated(size_t _n)
	{
		auto read = [this](const Lanes& _delay, const Lanes& _move, Lanes& _prev, size_t _s, double* _x)
		{
			// allpass interpolation keeps the level at every frequency
			Lanes a, x0, x1;
			std::array<int, kLines> whole;
			for (int i = 0; i < kLines; ++i)
			{
				const double d = _delay[i] + _move[i];
				whole[i] = static_cast<int>(d - 0.5);
				const double frac = d - whole[i];	// 0.5 .. 1.5
				a[i] = (1 - frac) / (1 + frac);
			}
			for (int i = 0; i < kLines; ++i)
			{
				const size_t at = m_write + _s - static_cast<size_t>(whole[i]);
				x0[i] = m_buf[i][at & m_mask];
				x1[i] = m_buf[i][(at - 1) & m_mask];
			}
			for (int i = 0; i < kLines; ++i) _x[i] = _prev[i] = a[i] * x0[i] + x1[i] - a[i] * _prev[i];
		};
		for (size_t s = 0; s < _n; ++s)
		{
			if (m_modDepth != m_depthTarget) m_modDepth += std::clamp(m_depthTarget - m_modDepth, -kDepthSlew, kDepthSlew);
			Lanes move;
			for (int i = 0; i < kLines; ++i)
			{
				move[i] = m_modDepth * m_sin[i];
				const double sn = m_sin[i] * m_turnCos[i] + m_cos[i] * m_turnSin[i];
				m_cos[i] = m_cos[i] * m_turnCos[i] - m_sin[i] * m_turnSin[i];
				m_sin[i] = sn;
			}
			read(m_delay, move, m_apPrev, s, &m_x[s * kLines]);
			if (m_fadeLeft) read(m_delayOld, move, m_apOld, s, &m_old[s * kLines]);
		}
		// back onto the circle: rounding would let the sines grow or fade over hours
		for (int i = 0; i < kLines; ++i)
		{
			const double g = 1.5 - 0.5 * (m_sin[i] * m_sin[i] + m_cos[i] * m_cos[i]);
			m_sin[i] *= g;
			m_cos[i] *= g;
		}
	}

	void Fdn::fadeLines(size_t _n)
	{
		for (size_t s = 0; s < _n; ++s)
		{
			const double left = m_fadeLeft > 0 ? static_cast<double>(--m_fadeLeft) / static_cast<double>(m_fadeLen) : 0.0;
			const double old = left * left * (3 - 2 * left);	// no corners
			for (int i = 0; i < kLines; ++i) m_x[s * kLines + i] += old * (m_old[s * kLines + i] - m_x[s * kLines + i]);
		}
		if (!m_fadeLeft) updateBlock();
	}

	void Fdn::shimmer(size_t _n)
	{
		if (m_shimmer == 0 && m_shimmerTarget == 0 && std::all_of(m_climb.begin(), m_climb.end(), [](const Climb& _c) { return _c.blend == 0; })) return;
		const double step = static_cast<double>(_n) / (kShimmerFadeSec * m_rate);
		m_shimmer += std::clamp(m_shimmerTarget - m_shimmer, -step, step);
		const size_t grain = m_window.size();
		const double lowGlide = 1 - std::exp(-2 * M_PI * kMakeUpHz / m_rate);
		for (size_t j = 0; j < kShimmerLines; ++j)
		{
			const int i = kClimbLines[j];
			const float* buf = m_buf[i].data();
			Climb& c = m_climb[j];
			const double blend = c.blend, gain = c.makeUp;
			c.blend = m_shimmer * (1 - m_hold[i]);	// Freeze holds the tail as it is: none of it climbs any further
			c.makeUp = makeUp(c.blend);
			for (size_t s = 0; s < _n; ++s)
			{
				double up = 0;
				for (size_t t = 0; t < 2; ++t)
				{
					// a sample further in the grain for every sample that goes by: twice the speed
					if (m_shifted) up += m_window[c.at[t]] * halfBand(buf, m_write + s + c.at[t] - (c.delay[t] + kReach + grain), m_mask);
					if (++c.at[t] < grain) continue;
					c.at[t] = 0;	// where the window is zero: the line may have another length by now
					c.delay[t] = static_cast<size_t>(m_delay[i]);
				}
				const double t = static_cast<double>(s + 1) / static_cast<double>(_n);
				double& x = m_x[s * kLines + static_cast<size_t>(i)];
				x += (blend + (c.blend - blend) * t) * (up - x);
				c.low += lowGlide * (x - c.low);
				x += (gain + (c.makeUp - gain) * t) * (x - c.low);
			}
		}
	}

	void Fdn::loseMore(size_t _n)
	{
		if (m_loss == 0 && m_lossGain[0] == 1) return;
		const Lanes from = m_lossGain;
		for (int i = 0; i < kLines; ++i) m_lossGain[i] = std::pow(10.0, -3 * m_loss * m_delay[i] / (m_t60 * m_rate));	// 60 dB in a decay time
		for (size_t s = 0; s < _n; ++s)
		{
			const double t = static_cast<double>(s + 1) / static_cast<double>(_n);
			for (int i = 0; i < kLines; ++i) m_v[s * kLines + i] *= from[i] + (m_lossGain[i] - from[i]) * t;
		}
	}

	void Fdn::holdLines(size_t _n)
	{
		if (!m_holding && std::all_of(m_hold.begin(), m_hold.end(), [](double _h) { return _h == 0; })) return;
		const double to = m_holding ? 1.0 : 0.0;
		for (size_t s = 0; s < _n; ++s)
			for (int i = 0; i < kLines; ++i)
			{
				if (m_hold[i] != to) m_hold[i] = std::clamp(m_hold[i] + (m_holding ? 1 : -1) / m_delay[i], 0.0, 1.0);
				double& v = m_v[s * kLines + i];
				v += m_hold[i] * (m_x[s * kLines + i] - v);
			}
	}

	void Fdn::processBlock(const float* _in, float* _outL, float* _outR, size_t _n)
	{
		std::array<double, kBlock> u;
		for (size_t s = 0; s < _n; ++s)
		{
			u[s] = _in[s];
			for (auto& d : m_diff) u[s] = d.process(u[s], kDiffuserGain);
		}

		if (modulated()) readLinesModulated(_n);
		else
		{
			readLines(m_delay, m_x.data(), _n);
			if (m_fadeLeft) readLines(m_delayOld, m_old.data(), _n);
			std::copy_n(&m_x[(_n - 1) * kLines], kLines, m_apPrev.begin());	// for when Depth is turned up: the interpolation goes on from here
			std::copy_n(&m_old[(_n - 1) * kLines], kLines, m_apOld.begin());
		}
		if (m_fadeLeft) fadeLines(_n);
		shimmer(_n);
		std::copy_n(m_x.begin(), _n * kLines, m_v.begin());
		m_atten.process(m_v.data(), _n);	// also while it holds: its state is then there when it decays again
		loseMore(_n);
		holdLines(_n);

		alignas(16) std::array<double, 2 * kBlock> out;
		for (size_t s = 0; s < _n; ++s)
		{
			double o1, o2;
			mixLines(&m_v[s * kLines], u[s], o1, o2);
			out[2 * s] = m_perOctave ? M_SQRT1_2 * (o1 + o2) : m_cosT * o1 + m_sinT * o2;
			out[2 * s + 1] = m_perOctave ? M_SQRT1_2 * (o1 - o2) : m_sinT * o1 + m_cosT * o2;
		}
		if (m_perOctave)
		{
			m_width.process(out.data(), _n);
			for (size_t s = 0; s < _n; ++s)
			{
				const double sum = out[2 * s], difference = out[2 * s + 1];
				out[2 * s] = sum + difference;
				out[2 * s + 1] = sum - difference;
			}
		}
		m_tone.process(out.data(), _n);
		for (size_t s = 0; s < _n; ++s)
		{
			_outL[s] = static_cast<float>(out[2 * s]);
			_outR[s] = static_cast<float>(out[2 * s + 1]);
		}

		for (int i = 0; i < kLines; ++i)
		{
			float* buf = m_buf[i].data();
			for (size_t s = 0; s < _n; ++s) buf[(m_write + s) & m_mask] = static_cast<float>(m_v[s * kLines + i]);
		}
		m_write = (m_write + _n) & m_mask;
	}

	void renderImpulse(const FdnRuntime& _rt, float* _outL, float* _outR, size_t _n)
	{
		Fdn net;
		net.prepare(_rt.rate);
		net.setDesign(_rt);
		net.reset();
		std::vector<float> in(_n, 0.0f);
		if (_n) in[0] = 1;
		net.process(in.data(), _outL, _outR, _n);
	}
}
