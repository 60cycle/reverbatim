#include "Reverb.h"

#include <algorithm>
#include <cmath>

namespace reverbatim
{
	namespace
	{
		constexpr size_t kChunk = 256;
		constexpr double kMaxPredelaySec = 0.5;
		constexpr float kSilence = 1e-10f;	// -200 dB
		constexpr double kInputFadeSec = 0.005;	// Freeze mutes the input: a hard cut would be held as a click

		bool silent(const float* _x, size_t _n)
		{
			int loud = 0;	// no early way out: this way it runs as vectors
			for (size_t i = 0; i < _n; ++i) loud |= std::abs(_x[i]) > kSilence;
			return !loud;
		}

		double besselI0(double _x)
		{
			double sum = 1, term = 1;
			for (int k = 1; k < 50; ++k)
			{
				term *= (_x / (2 * k)) * (_x / (2 * k));
				sum += term;
				if (term < 1e-12 * sum) break;
			}
			return sum;
		}

		// to another sample rate: a windowed sinc (Kaiser), 32 zero crossings to either side
		std::vector<float> resample(const std::vector<float>& _x, double _from, double _to)
		{
			if (_from == _to || _x.empty()) return _x;
			const double ratio = _to / _from;
			const size_t nOut = static_cast<size_t>(std::llround(static_cast<double>(_x.size()) * ratio));
			const double cutoff = std::min(1.0, ratio) * 0.95;
			const double half = 32.0 / cutoff;	// input samples either side
			const double beta = 8.0, i0b = besselI0(beta);
			std::vector<float> y(nOut);
			for (size_t j = 0; j < nOut; ++j)
			{
				const double t = static_cast<double>(j) / ratio;
				const long a = static_cast<long>(std::ceil(t - half)), b = static_cast<long>(std::floor(t + half));
				double s = 0;
				for (long i = std::max(0L, a); i <= b && i < static_cast<long>(_x.size()); ++i)
				{
					const double d = t - static_cast<double>(i);
					const double arg = M_PI * cutoff * d;
					const double sinc = std::abs(arg) < 1e-12 ? 1.0 : std::sin(arg) / arg;
					const double r = d / half;
					const double win = std::abs(r) >= 1 ? 0.0 : besselI0(beta * std::sqrt(1 - r * r)) / i0b;
					s += _x[i] * cutoff * sinc * win;
				}
				y[j] = static_cast<float>(s);
			}
			return y;
		}
	}

	std::shared_ptr<Design> buildDesign(const Fit& _fit, const Controls& _c, double _rate)
	{
		auto d = std::make_shared<Design>();
		d->rate = _rate;
		d->fdn = designFdn(_fit.fdn, _c, _rate);

		std::array<std::vector<float>, 2> h = { resample(_fit.early[0], _fit.rate, _rate), resample(_fit.early[1], _fit.rate, _rate) };
		const size_t L = h[0].size();

		// what the network plays before te: rendered with the very code that runs it
		std::array<std::vector<float>, 2> f = { std::vector<float>(L), std::vector<float>(L) };
		{
			// as it decays, frozen or not: what went in before Freeze is still to be taken back out after it.
			// And at rest, moving or not: where the lines will be in their movement when a sound comes in is not known, so one
			// place is as good as another, and this one stays when Depth and Rate are turned. What Shimmer adds is at another
			// pitch: there is nothing to take it out with
			FdnRuntime rt = d->fdn;
			rt.hold = false;
			rt.modDepth = 0;
			rt.shifted = false;
			renderImpulse(rt, f[0].data(), f[1].data(), L);
		}

		// the fade: the IR and the network are two different signals, so their powers add, not their amplitudes.
		// The IR goes out as cos and the network comes in as sin, and the level holds across the hand-over
		// The bridge: where the network is not yet as loud as the IR, the IR goes out to what is missing, and on from there
		const size_t te = _fit.bridge.empty() ? L : std::min(L, static_cast<size_t>(_fit.teSec * _rate));
		const double onward = bridgeGain(_fit.bridge, 0);
		const size_t fadeN = std::min(te, static_cast<size_t>(_fit.fadeSec * _rate));
		for (size_t i = 0; i < L; ++i)
		{
			double wIr = 1, wNet = 0;
			if (i >= te)
			{
				wIr = bridgeGain(_fit.bridge, static_cast<double>(i - te) / _rate);
				wNet = 1;
			}
			else if (i + fadeN >= te && fadeN)
			{
				const double x = static_cast<double>(i + fadeN - te) / static_cast<double>(fadeN);
				wNet = std::sin(M_PI / 2 * x);
				wIr = std::hypot(std::cos(M_PI / 2 * x), wNet * onward);
			}
			for (int c = 0; c < 2; ++c)
			{
				h[c][i] = static_cast<float>(h[c][i] * wIr);
				f[c][i] = static_cast<float>(f[c][i] * (1 - wNet));	// taken back out: what stays is wNet * network
			}
		}
		d->early = Convolver::makeKernel(h);
		d->fdnEarly = Convolver::makeKernel(f);
		return d;
	}

	double wetGain(const Fit& _fit, double _rate)
	{
		const Controls c;
		const auto d = buildDesign(_fit, c, _rate);
		const size_t n = static_cast<size_t>((std::clamp(longestT60(_fit.fdn, c), 0.1, 10.0) + _fit.teSec) * _rate);
		const wav::Audio h = renderImpulse(*d, 0, n);
		double e = 0;
		for (const auto& ch : h.channels)
			for (float v : ch) e += static_cast<double>(v) * v;
		e /= static_cast<double>(h.channels.size());
		return e > 1e-12 ? std::clamp(1 / std::sqrt(e), 0.01, 100.0) : 1.0;
	}

	void Reverb::prepare(double _rate, double _maxEarlySec)
	{
		m_rate = _rate;
		m_fdn.prepare(_rate);
		const size_t taps = static_cast<size_t>(_maxEarlySec * _rate) + 1;
		m_conv.prepare(taps / Convolver::B + 2);
		m_pre.prepare(_rate, kMaxPredelaySec);
		m_mono.assign(kChunk, 0.0f);
		m_fl.assign(kChunk, 0.0f);
		m_fr.assign(kChunk, 0.0f);
		m_sleepAfter = static_cast<size_t>((kMaxPredelaySec + std::max(kMaxDelaySec * 1.1, _maxEarlySec)) * _rate) + kChunk;
		reset();
	}

	void Reverb::setDesign(const Design* _d)
	{
		m_design = _d;
		if (!_d) { m_conv.setKernels(nullptr, nullptr); return; }
		m_fdn.setDesign(_d->fdn);
		m_conv.setKernels(&_d->early, &_d->fdnEarly);
	}

	void Reverb::reset()
	{
		m_fdn.reset();
		m_conv.reset();
		m_pre.reset();
		settle();
		m_quiet = m_sleepAfter;
	}

	void Reverb::settle()
	{
		m_fdn.settle();
		m_conv.settle();
		m_pre.settle();
		m_late = m_lateTarget;
		m_input = inputTarget();
		m_follower.reset();
		m_shorten = m_shortenTarget;
	}

	void Reverb::process(const float* _inL, const float* _inR, float* _outL, float* _outR, size_t _n)
	{
		if (!m_design)
		{
			std::fill(_outL, _outL + _n, 0.0f);
			std::fill(_outR, _outR + _n, 0.0f);
			return;
		}
		for (size_t off = 0; off < _n; off += kChunk)
		{
			const size_t n = std::min(kChunk, _n - off);
			const float *inL = _inL + off, *inR = _inR + off;
			const bool quiet = silent(inL, n) && silent(inR, n);
			if (m_quiet >= m_sleepAfter)
			{
				// asleep: the tail is gone. Nothing is left to hear a control glide, also when a sound comes in now
				settle();
				if (quiet)
				{
					std::fill_n(_outL + off, n, 0.0f);
					std::fill_n(_outR + off, n, 0.0f);
					continue;
				}
			}
			processChunk(inL, inR, _outL + off, _outR + off, n);
			// the network itself, not what is let out of it: Late may be off now and up again later
			m_quiet = quiet && silent(m_fl.data(), n) && silent(m_fr.data(), n) ? std::min(m_quiet + n, m_sleepAfter) : 0;
		}
	}

	void Reverb::follow(const float* _inL, const float* _inR, size_t _n)
	{
		if (m_shorten == 0 && m_shortenTarget == 0) return m_follower.reset();
		for (size_t off = 0; off < _n; off += kControlStep)
		{
			const size_t n = std::min(kControlStep, _n - off);
			m_shorten = towards(m_shorten, m_shortenTarget, glide(kGlideSec, m_rate, n));
			m_follower.process(_inL + off, _inR + off, n, m_releaseSec, m_rate);
		}
		m_fdn.setExtraLoss(m_follower.value() * (1 / (1 - m_shorten) - 1));
	}

	void Reverb::processChunk(const float* _inL, const float* _inR, float* _outL, float* _outR, size_t _n)
	{
		const float input = inputTarget(), inputStep = static_cast<float>(1 / (kInputFadeSec * m_rate));
		m_pre.process(_inL, _inR, m_mono.data(), _n);
		for (size_t i = 0; i < _n; ++i)
		{
			if (m_input != input) m_input = std::clamp(m_input + (input > m_input ? inputStep : -inputStep), 0.0f, 1.0f);
			m_mono[i] *= m_input;
		}
		follow(_inL, _inR, _n);
		m_fdn.process(m_mono.data(), m_fl.data(), m_fr.data(), _n);
		m_conv.process(m_mono.data(), _outL, _outR, _n);
		for (size_t i = 0; i < _n; ++i)
		{
			// onto the target once close: a float creeping towards it stops short, and the early part is then not exact
			m_late = std::abs(m_lateTarget - m_late) < 1e-4f ? m_lateTarget : m_late + 0.002f * (m_lateTarget - m_late);
			_outL[i] += m_late * m_fl[i];
			_outR[i] += m_late * m_fr[i];
		}
	}

	wav::Audio renderImpulse(const Design& _d, double _predelaySec, size_t _length, float _early, float _late)
	{
		Reverb r;
		r.prepare(_d.rate);
		r.setLevels(_early, _late);
		r.setDesign(&_d);
		r.setPredelay(_predelaySec);
		r.reset();
		wav::Audio out;
		out.rate = _d.rate;
		out.channels.assign(2, std::vector<float>(_length));
		std::vector<float> in(_length, 0.0f);
		if (_length) in[0] = 1;
		r.process(in.data(), in.data(), out.channels[0].data(), out.channels[1].data(), _length);
		return out;
	}
}
