#include "Match.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

#include "../core/Bands.h"
#include "../core/Fft.h"
#include "../core/Math.h"

namespace reverbatim
{
	namespace
	{
		constexpr double kDbOfRatio = 4.342944819;	// 10 / ln 10: a small relative difference in dB
		constexpr double kLeastDb = 0.3, kLeastCorrelation = 0.03;	// nobody hears less: closer than this is not better
		constexpr double kLeastValues = 3;	// a stretch with fewer independent values has no level to speak of

		using Signal = std::vector<std::complex<double>>;	// left and right as real and imaginary part: one transform does both

		size_t reduction(double _rate, double _hi)
		{
			size_t by = 1;
			while (_rate / (2.0 * static_cast<double>(by)) >= std::max(2000.0, 4 * _hi)) by *= 2;
			return by;
		}
		double bandRate(double _rate, double _hi) { return _rate / static_cast<double>(reduction(_rate, _hi)); }

		// the bands of a signal, cut straight out of its spectrum
		class Spectrum
		{
		public:
			Spectrum(const wav::Audio& _a, size_t _start, size_t _frames) : m_n(_frames), m_rate(_a.rate), m_fft(nextPow2(_frames + static_cast<size_t>(_a.rate / 4))), m_x(m_fft.size())
			{
				const auto& l = _a.channels[0];
				const auto& r = _a.channels[std::min<size_t>(1, _a.channels.size() - 1)];
				for (size_t i = 0; i < m_n && _start + i < l.size(); ++i) m_x[i] = { l[_start + i], r[_start + i] };
				m_fft.transform(m_x.data(), false);
			}
			// at a rate of its own (bandRate): the bass needs no more, and is most of the bands
			Signal band(double _lo, double _hi)
			{
				const size_t by = reduction(m_rate, _hi), N = m_x.size(), M = N / by;
				Signal y(M);
				const double bin = m_rate / static_cast<double>(N), scale = 1 / static_cast<double>(by);
				for (size_t i = static_cast<size_t>(std::ceil(_lo / bin)); i < M / 2 && static_cast<double>(i) * bin < _hi; ++i)
				{
					y[i] = m_x[i] * scale;
					y[M - i] = m_x[N - i] * scale;
				}
				m_fft.transform(y.data(), true, M);
				y.resize(m_n / by);
				return y;
			}

		private:
			size_t m_n;
			double m_rate;
			Fft<double> m_fft;
			Signal m_x;
		};

		double power(std::complex<double> _v, int _c) { return _c ? _v.imag() * _v.imag() : _v.real() * _v.real(); }

		// energy added up, so that any stretch is one difference
		std::vector<double> running(const Signal& _x, int _c)
		{
			std::vector<double> s(_x.size() + 1, 0.0);
			for (size_t i = 0; i < _x.size(); ++i) s[i + 1] = s[i] + power(_x[i], _c);
			return s;
		}

		// The level of one side of one band over time, smoothed, and its noise
		class Envelope
		{
		public:
			Envelope(const std::vector<double>& _sum, size_t _window) : m_sum(_sum), m_half(std::max<size_t>(1, _window / 2))
			{
				const size_t n = m_sum.size() - 1, a = n - n / 14, b = n - n / 50;	// short of the very end, where many IRs are faded
				m_noise = b > a ? (m_sum[b] - m_sum[a]) / static_cast<double>(b - a) : 0;
			}
			double at(size_t _i) const
			{
				const size_t n = m_sum.size() - 1, a = _i > m_half ? _i - m_half : 0, b = std::min(n, _i + m_half);
				return (m_sum[b] - m_sum[a]) / static_cast<double>(b - a);
			}
			double noise() const { return m_noise; }
			// the first sample from _from on that is _db below _ref; the end: none
			size_t fallsTo(size_t _from, double _ref, double _db) const
			{
				const double level = _ref * std::pow(10.0, -_db / 10);
				size_t i = _from;
				while (i < m_sum.size() - 1 && at(i) >= level) ++i;
				return i;
			}
			// how many independent values a band _width Hz wide has in a stretch: fewer the more it decays in it
			double values(size_t _a, size_t _b, double _width, double _rate) const
			{
				double s = 0, s2 = 0;
				const size_t step = std::max<size_t>(1, (_b - _a) / 200);
				size_t n = 0;
				for (size_t i = _a; i < _b; i += step, ++n) { const double e = at(i); s += e; s2 += e * e; }
				return s2 > 0 ? _width * s * s / s2 * static_cast<double>(_b - _a) / static_cast<double>(n) / _rate : 0;
			}

		private:
			const std::vector<double>& m_sum;
			size_t m_half;
			double m_noise = 0;
		};

		// the mean square of differences, each over the one to expect
		struct Mean
		{
			double sum = 0, abs = 0;
			int n = 0;
			void add(double _difference, double _expected, double _least)
			{
				sum += _difference * _difference / (_expected * _expected + _least * _least);
				abs += std::abs(_difference);
				++n;
			}
			double rms() const { return n ? std::sqrt(sum / n) : 0; }
		};

		double correlation(const Signal& _x, size_t _a, size_t _b)
		{
			double ll = 0, rr = 0, lr = 0;
			for (size_t i = _a; i < _b; ++i) { ll += power(_x[i], 0); rr += power(_x[i], 1); lr += _x[i].real() * _x[i].imag(); }
			return ll > 0 && rr > 0 ? lr / std::sqrt(ll * rr) : 1;
		}
	}

	double Match::total() const
	{
		return std::sqrt(0.45 * tone * tone + 0.2 * handOver * handOver + 0.25 * stereo * stereo + 0.1 * density * density + 0.1 * ringing * ringing);
	}

	const char* Match::say(double _total)
	{
		// where the rooms of tests/rooms and factory/ lie: most within 1.3, a reverb that is not a room above 2.5
		if (_total <= 1) return "as close as a second recording";
		if (_total <= 1.3) return "very close";
		if (_total <= 1.8) return "close";
		if (_total <= 2.5) return "near";
		return "far off";
	}

	const char* Match::furthest() const
	{
		const std::pair<double, const char*> parts[] = { { tone, "tone" }, { handOver, "hand-over" }, { stereo, "stereo" }, { density, "echo density" }, { ringing, "ringing" } };
		const auto* most = std::max_element(std::begin(parts), std::end(parts), [](const auto& _a, const auto& _b) { return _a.first < _b.first; });
		return most->first > 1 ? most->second : "";
	}

	MatchTarget::MatchTarget(const wav::Audio& _ir, size_t _start, double _fromSec) : m_rate(_ir.rate)
	{
		if (_start >= _ir.frames()) return;
		m_frames = _ir.frames() - _start;
		m_fromSec = _fromSec;
		if ((_fromSec + 0.05) * m_rate >= static_cast<double>(m_frames)) return;
		Spectrum spectrum(_ir, _start, m_frames);
		const double top = std::min(0.45 * m_rate, 18000.0);

		// the stretch, if it has a level: the IR's noise is taken off, a model has none
		auto add = [](Band& _b, double _rate, int _side, const std::vector<double>& _sum, const Envelope& _env, size_t _from, size_t _to)
		{
			const double values = _env.values(_from, _to, _b.hi - _b.lo, _rate);
			const double energy = _sum[_to] - _sum[_from] - _env.noise() * static_cast<double>(_to - _from);
			if (values >= kLeastValues && energy > 0) _b.stretches.push_back({ _side, _from, _to, energy, kDbOfRatio * std::sqrt(2 / values) });
		};

		// third octaves, 50 Hz .. 16 kHz
		for (int j = 3; j < kToneBands; ++j)
		{
			Band b;
			b.lo = toneHz(j) * std::pow(2.0, -1.0 / 6);
			b.hi = toneHz(j) * std::pow(2.0, 1.0 / 6);
			if (b.hi > top) break;
			const Signal x = spectrum.band(b.lo, b.hi);
			const double rate = bandRate(m_rate, b.hi);
			const size_t begin = static_cast<size_t>(m_fromSec * rate), frames = x.size();
			for (int c = 0; c < 2; ++c)
			{
				const auto sum = running(x, c);
				const Envelope env(sum, static_cast<size_t>(std::max(0.04, 4 / (b.hi - b.lo)) * rate));
				const double ref = env.at(begin);
				size_t from = begin;
				for (double down = 10; down <= 30; down += 10)
				{
					if (ref * std::pow(10.0, -down / 10) < 4 * env.noise()) break;	// 6 dB clear of the noise
					const size_t to = env.fallsTo(from, ref, down);
					if (to >= frames) break;
					if (to - from >= static_cast<size_t>(0.01 * rate)) add(b, rate, c, sum, env, from, to);
					from = to;
				}
			}
			m_thirds.push_back(std::move(b));
		}

		// octaves, 125 Hz .. 8 kHz
		for (int k = 2; k < kBands - 1; ++k)
		{
			Band b;
			b.lo = bandHz(k) * M_SQRT1_2;
			b.hi = bandHz(k) * M_SQRT2;
			if (b.hi > top) break;
			const Signal x = spectrum.band(b.lo, b.hi);
			const double rate = bandRate(m_rate, b.hi);
			const size_t begin = static_cast<size_t>(m_fromSec * rate), frames = x.size();
			const size_t step = static_cast<size_t>(0.03 * rate);
			size_t end = frames;	// 20 dB down, or near the noise, on the side that is there first
			double values = 0;
			for (int c = 0; c < 2; ++c)
			{
				const auto sum = running(x, c);
				const Envelope env(sum, step);
				for (size_t a = begin; a < begin + 3 * step && a + step < frames && env.at(a + step / 2) > 4 * env.noise(); a += step) add(b, rate, c, sum, env, a, a + step);
				const double ref = env.at(begin), clear = env.noise() > 0 ? 10 * std::log10(std::max(ref, 1e-300) / env.noise()) - 10 : 20;
				end = std::min(end, clear > 3 ? env.fallsTo(begin, ref, std::min(20.0, clear)) : begin);
				if (end > begin) values = env.values(begin, end, b.hi - b.lo, rate);
			}
			if (_ir.channels.size() > 1 && values >= 2 * kLeastValues)
			{
				b.end = end;
				b.correlation = correlation(x, begin, end);
				b.expectedCorrelation = (1 - b.correlation * b.correlation) / std::sqrt(values);
			}
			m_octaves.push_back(std::move(b));
		}
	}

	Match MatchTarget::against(const wav::Audio& _model, size_t _start) const
	{
		Match r;
		if (m_thirds.empty() || _model.channels.empty() || _model.rate != m_rate) return r;
		Spectrum spectrum(_model, _start, m_frames);
		Mean tone, hand, stereo;
		auto levels = [](Mean& _m, const Band& _b, const Signal& _x)
		{
			const std::array<std::vector<double>, 2> sum = { running(_x, 0), running(_x, 1) };
			for (const Stretch& s : _b.stretches)
			{
				const double energy = sum[s.side][s.to] - sum[s.side][s.from];
				_m.add(std::clamp(10 * std::log10(std::max(energy, 1e-9 * s.energy) / s.energy), -20.0, 20.0), s.expectedDb, kLeastDb);
			}
		};
		for (const Band& b : m_thirds)
			if (!b.stretches.empty()) levels(tone, b, spectrum.band(b.lo, b.hi));
		for (const Band& b : m_octaves)
		{
			const Signal x = spectrum.band(b.lo, b.hi);
			levels(hand, b, x);
			if (b.end) stereo.add(correlation(x, static_cast<size_t>(m_fromSec * bandRate(m_rate, b.hi)), b.end) - b.correlation, b.expectedCorrelation, kLeastCorrelation);
		}
		r.tone = tone.rms();
		r.toneDb = tone.n ? tone.abs / tone.n : 0;
		r.cells = tone.n;
		r.handOver = hand.rms();
		r.stereo = stereo.rms();
		return r;
	}
}
