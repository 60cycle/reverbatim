#include "Analysis.h"

#include <algorithm>
#include <complex>
#include <functional>

#include "../core/Fft.h"
#include "../core/Math.h"

namespace reverbatim
{
	namespace
	{
		struct Line
		{
			double slope = 0, icpt = 0;
			bool ok = false;
		};

		Line regress(const std::vector<double>& _t, const std::vector<double>& _y, size_t _n)
		{
			Line l;
			if (_n < 2) return l;
			double st = 0, sy = 0;
			for (size_t i = 0; i < _n; ++i) { st += _t[i]; sy += _y[i]; }
			const double mt = st / _n, my = sy / _n;
			double stt = 0, sty = 0;
			for (size_t i = 0; i < _n; ++i) { stt += (_t[i] - mt) * (_t[i] - mt); sty += (_t[i] - mt) * (_y[i] - my); }
			if (stt <= 0) return l;
			l.slope = sty / stt;
			l.icpt = my - l.slope * mt;
			l.ok = true;
			return l;
		}

		double meanOf(const std::vector<double>& _e, size_t _a, size_t _b)
		{
			_b = std::min(_b, _e.size());
			if (_a >= _b) return 0;
			double s = 0;
			for (size_t i = _a; i < _b; ++i) s += _e[i];
			return s / static_cast<double>(_b - _a);
		}

		double correlationOf(const std::vector<double>& _l, const std::vector<double>& _r, size_t _a, size_t _b)
		{
			double ll = 0, rr = 0, lr = 0;
			for (size_t i = _a; i < std::min(_b, _l.size()); ++i) { ll += _l[i] * _l[i]; rr += _r[i] * _r[i]; lr += _l[i] * _r[i]; }
			return ll > 0 && rr > 0 ? lr / std::sqrt(ll * rr) : 1.0;
		}

		double toDb(double _p) { return 10.0 * std::log10(_p + 1e-300); }

		// the last tenth of an IR is taken for its noise
		size_t noiseTail(size_t _n) { return _n / 10; }

		// the bands' amplitude masks sum to one: the bands add up to the signal
		double bandMask(int _k, double _hz)
		{
			const double pos = std::log2(std::max(_hz, 1e-3) / bandHz(0));	// 0 at the first centre, 1 per octave
			if (pos <= 0) return _k == 0 ? 1.0 : 0.0;
			if (pos >= kBands - 1) return _k == kBands - 1 ? 1.0 : 0.0;
			const int lo = static_cast<int>(std::floor(pos));
			const double x = pos - lo;
			if (_k == lo) return std::cos(M_PI / 2 * x) * std::cos(M_PI / 2 * x);
			if (_k == lo + 1) return std::sin(M_PI / 2 * x) * std::sin(M_PI / 2 * x);
			return 0.0;
		}

		// _x: one side or two, _fn gets as many. Two go through one transform, as its real and its imaginary part.
		// A band comes at a rate of its own, which _fn gets: what lies far below Nyquist needs no more, and the bass is most of the bands
		constexpr double kLeastBandRate = 4000;	// for a decay curve with a value per millisecond
		void forEachBand(const std::vector<std::vector<double>>& _x, double _rate, const std::function<void(int, const std::vector<std::vector<double>>&, double)>& _fn)
		{
			if (_x.empty()) return;
			const size_t n = _x[0].size();
			const bool two = _x.size() > 1;
			const size_t N = nextPow2(n + static_cast<size_t>(_rate * 0.25));
			Fft<double> fft(N);
			std::vector<std::complex<double>> X(N);
			for (size_t i = 0; i < n; ++i) X[i] = { _x[0][i], two ? _x[1][i] : 0.0 };
			fft.transform(X.data(), false);
			std::vector<std::complex<double>> Y;
			std::vector<std::vector<double>> band(_x.size());
			for (int k = 0; k < kBands; ++k)
			{
				// a band ends at the centre of the next one; four times that, so that its squares are smooth as well
				size_t by = 1;
				while (k < kBands - 1 && _rate / (2.0 * static_cast<double>(by)) >= std::max(kLeastBandRate, 4 * bandHz(k + 1))) by *= 2;
				const size_t M = N / by;
				const double scale = 1 / static_cast<double>(by);
				Y.assign(M, 0.0);
				for (size_t i = 0; i <= M / 2; ++i)
				{
					const double m = scale * bandMask(k, static_cast<double>(i) * _rate / static_cast<double>(N));
					Y[i] = X[i] * m;
					if (i && i < M / 2) Y[M - i] = X[N - i] * m;
				}
				fft.transform(Y.data(), true, M);
				const size_t frames = (n + by - 1) / by;
				for (auto& b : band) b.resize(frames);
				for (size_t i = 0; i < frames; ++i)
				{
					band[0][i] = Y[i].real();
					if (two) band[1][i] = Y[i].imag();
				}
				_fn(k, band, _rate * scale);
			}
		}

		// Where a band's decay meets its noise
		struct Floor
		{
			size_t at = 0;		// the sample where the decay reaches the noise: its curve is taken up to here
			double beyond = 0;	// the energy the decay would still have had from there on
			double noise = 0;	// mean square per sample
			Line decay;			// the level in dB over seconds, where it is above the noise
		};

		// Lundeby: find where the decay meets the noise, then measure the noise past that point. _e: the band, squared
		Floor findFloor(const std::vector<double>& _e, size_t _te, double _fs, double _hz)
		{
			const size_t n = _e.size();
			Floor f;
			f.at = n;
			f.noise = meanOf(_e, n - noiseTail(n), n);
			if (f.noise <= 0) return f;
			// In windows of at least three periods of the band: in a shorter one a zero crossing looks like the end of the decay
			const double least = 3 / _hz;
			size_t W = std::max<size_t>(1, static_cast<size_t>(std::max(0.01, least) * _fs));
			for (int it = 0; it < 6; ++it)
			{
				std::vector<double> t, db;
				for (size_t a = _te; a + W <= n; a += W)
				{
					t.push_back((static_cast<double>(a) + W / 2.0) / _fs);
					db.push_back(toDb(meanOf(_e, a, a + W)));
				}
				const double nDb = toDb(f.noise);
				size_t m = 0;
				while (m < db.size() && db[m] > nDb + (it == 0 ? 10.0 : 5.0)) ++m;
				if (m < 3) break;
				const Line l = regress(t, db, m);
				if (!l.ok || l.slope >= -0.01) break;
				f.decay = l;
				const double tcSec = (nDb - l.icpt) / l.slope;
				const size_t newTc = static_cast<size_t>(std::clamp(tcSec * _fs, static_cast<double>(_te + 1), static_cast<double>(n)));
				const double t10 = -10.0 / l.slope;
				W = std::clamp<size_t>(static_cast<size_t>(std::max(t10 / 5, least) * _fs), 1, static_cast<size_t>(std::max(0.05, least) * _fs));
				const size_t ns = std::min<size_t>(newTc + static_cast<size_t>(t10 * _fs), n - noiseTail(n));
				f.noise = meanOf(_e, ns, n);
				const bool settled = (newTc > f.at ? newTc - f.at : f.at - newTc) < W;
				f.at = newTc;
				if (it > 0 && settled) break;
			}
			if (f.decay.ok && f.at < n)
			{
				const double pTc = std::pow(10.0, (f.decay.icpt + f.decay.slope * static_cast<double>(f.at) / _fs) / 10.0);
				f.beyond = pTc * _fs * 10.0 / (std::log(10.0) * -f.decay.slope);
			}
			else f.at = n;
			return f;
		}

		// Schroeder: the energy still to come at every sample, up to where the noise begins
		std::vector<double> energyToCome(const std::vector<double>& _e, const Floor& _f)
		{
			std::vector<double> edc(_f.at + 1);
			edc[_f.at] = _f.beyond;
			for (size_t i = _f.at; i-- > 0;) edc[i] = edc[i + 1] + _e[i];
			return edc;
		}

		BandDecay analyseBand(const std::vector<double>& _x, double _fs, double _hz, size_t _te, bool _noiseFree, double _forcedRange, double _mostRange)
		{
			BandDecay r;
			const size_t n = _x.size();
			if (_te + 2 >= n) return r;
			std::vector<double> e(n);
			for (size_t i = 0; i < n; ++i) e[i] = _x[i] * _x[i];

			Floor floor;
			floor.at = n;
			if (!_noiseFree) floor = findFloor(e, _te, _fs, _hz);
			const size_t tc = floor.at;
			const double noise = floor.noise;
			const Line& env = floor.decay;

			const std::vector<double> edc = energyToCome(e, floor);
			const double perSecond = 1 / _fs;	// energy, whatever rate the band comes at
			for (size_t ms = 0, i = 0; i < tc; i = static_cast<size_t>(static_cast<double>(++ms) * _fs / 1000)) r.edcDb.push_back(static_cast<float>(toDb(edc[i] * perSecond)));

			r.directPower = std::max(0.0, meanOf(e, _te, _te + static_cast<size_t>(0.05 * _fs)) - noise);
			if (edc[_te] <= 0) return r;

			// the range the decay is read over: what was asked for, or as much as stands clear of the noise by 10 dB
			double R = _mostRange;
			if (_forcedRange > 0) R = _forcedRange;
			else if (!_noiseFree && noise > 0)
			{
				const double atTe = env.ok ? env.icpt + env.slope * static_cast<double>(_te) / _fs
										   : toDb(meanOf(e, _te, _te + static_cast<size_t>(0.01 * _fs)));
				R = std::clamp(atTe - toDb(noise) - 10.0, 0.0, _mostRange);
			}
			r.rangeDb = R;

			// the decay: a line through the curve from te down to that
			const double y0 = toDb(edc[_te]);
			const size_t step = std::max<size_t>(1, static_cast<size_t>(_fs / 2000));
			std::vector<double> t, y;
			auto over = [&](double _range)
			{
				for (size_t i = _te + step * t.size(); i < tc; i += step)
				{
					const double v = toDb(edc[i]);
					if (v < y0 - _range) break;
					t.push_back(static_cast<double>(i) / _fs);
					y.push_back(v);
				}
				return regress(t, y, t.size());
			};
			const Line l = over(R);
			const size_t count = t.size();
			const double last = count ? y.back() : y0;
			if (!l.ok || l.slope >= 0) return r;
			r.t60 = r.t60Onward = -60.0 / l.slope;
			const double tau = 10.0 / (std::log(10.0) * -l.slope) * _fs;
			r.tailPower = std::pow(10.0, (l.icpt + l.slope * static_cast<double>(_te) / _fs) / 10.0) / tau;
			// with noise under it but no decay found above it, what was measured is the noise, which falls for as long as the IR lasts
			const bool found = _noiseFree || noise <= 0 || env.ok;
			r.valid = found && R >= 8 && (y0 - last) >= 0.8 * R && count >= 5;
			if (_noiseFree && R < _mostRange)
				if (const Line on = over(_mostRange); on.ok && on.slope < 0) r.t60Onward = -60.0 / on.slope;
			return r;
		}

		// the energy of _x[_from, _from + _length) per tone band: one transform, the bins added up per band.
		// Everything below the bottom band counts to it, everything above the top one to that
		ToneArray toneEnergies(const std::vector<double>& _x, double _rate, size_t _from, size_t _length)
		{
			ToneArray e{};
			if (_from >= _x.size()) return e;
			const size_t n = std::min(_length, _x.size() - _from);
			if (n < 16) return e;
			const size_t N = nextPow2(n);
			Fft<double> fft(N);
			std::vector<std::complex<double>> X(N);
			const size_t taper = std::min(n / 4, static_cast<size_t>(0.002 * _rate));	// no click at either end
			for (size_t i = 0; i < n; ++i)
			{
				double w = 1;
				if (i < taper) w = 0.5 - 0.5 * std::cos(M_PI * static_cast<double>(i) / static_cast<double>(taper));
				else if (n - 1 - i < taper) w = 0.5 - 0.5 * std::cos(M_PI * static_cast<double>(n - 1 - i) / static_cast<double>(taper));
				X[i] = _x[_from + i] * w;
			}
			fft.transform(X.data(), false);
			for (size_t i = 1; i < N / 2; ++i)
			{
				const double hz = static_cast<double>(i) * _rate / static_cast<double>(N);
				if (hz < 10) continue;
				const long j = std::lround(3.0 * std::log2(hz / toneHz(0)));
				e[static_cast<size_t>(std::clamp(j, 0L, static_cast<long>(kToneBands - 1)))] += 2.0 * std::norm(X[i]) / static_cast<double>(N);
			}
			return e;
		}

		// normalized echo density, one value per millisecond: 1 where the signal is as dense as noise
		std::vector<float> echoDensity(const std::vector<double>& _x, double _rate, double _seconds)
		{
			const size_t n = _x.size();
			const size_t W = static_cast<size_t>(0.02 * _rate) | 1;
			const size_t hop = std::max<size_t>(1, static_cast<size_t>(_rate / 1000));
			std::vector<double> w(W);
			for (size_t i = 0; i < W; ++i) w[i] = 0.5 - 0.5 * std::cos(2 * M_PI * (static_cast<double>(i) + 0.5) / static_cast<double>(W));
			std::vector<float> out;
			const double erfcNorm = std::erfc(1.0 / std::sqrt(2.0));
			const size_t end = std::min(n, static_cast<size_t>(_seconds * _rate));
			for (size_t c = 0; c < end; c += hop)
			{
				double sw = 0, s2 = 0;
				const long a = static_cast<long>(c) - static_cast<long>(W / 2);
				for (size_t i = 0; i < W; ++i)
				{
					const long j = a + static_cast<long>(i);
					if (j < 0 || j >= static_cast<long>(n)) continue;
					sw += w[i];
					s2 += w[i] * _x[j] * _x[j];
				}
				if (sw <= 0 || s2 <= 0) { out.push_back(0); continue; }
				const double sigma = std::sqrt(s2 / sw);
				double cnt = 0;
				for (size_t i = 0; i < W; ++i)
				{
					const long j = a + static_cast<long>(i);
					if (j < 0 || j >= static_cast<long>(n)) continue;
					if (std::abs(_x[j]) > sigma) cnt += w[i];
				}
				out.push_back(static_cast<float>(cnt / sw / erfcNorm));
			}
			return out;
		}

		// 1 ms before the first sample within 20 dB of the peak
		size_t findStart(const wav::Audio& _ir)
		{
			float peak = 0;
			for (const auto& c : _ir.channels)
				for (float v : c) peak = std::max(peak, std::abs(v));
			if (peak <= 0) return 0;
			size_t first = _ir.frames();
			for (const auto& c : _ir.channels)
				for (size_t i = 0; i < c.size() && i < first; ++i)
					if (std::abs(c[i]) >= peak * 0.1f) { first = i; break; }
			const size_t back = static_cast<size_t>(0.001 * _ir.rate);
			return first > back ? first - back : 0;
		}
	}

	double Analysis::t60(int _band) const
	{
		double s = 0;
		for (const auto& c : channels) s += c.bands[_band].t60;
		return channels.empty() ? 0 : s / static_cast<double>(channels.size());
	}

	double Analysis::t60Onward(int _band) const
	{
		double s = 0;
		for (const auto& c : channels) s += c.bands[_band].t60Onward;
		return channels.empty() ? 0 : s / static_cast<double>(channels.size());
	}

	bool Analysis::valid(int _band) const
	{
		bool v = !channels.empty();
		for (const auto& c : channels) v = v && c.bands[_band].valid;
		return v;
	}

	double tailTexture(const std::vector<double>& _x, double _rate, size_t _from, size_t _length, double _t60, double _loHz, double _hiHz)
	{
		if (_from >= _x.size() || _t60 <= 0) return 0;
		const size_t n = std::min(_length, _x.size() - _from);
		if (n < 64) return 0;
		const size_t N = nextPow2(2 * n);
		Fft<double> fft(N);
		std::vector<std::complex<double>> X(N);
		for (size_t i = 0; i < n; ++i)
		{
			const double w = 0.5 - 0.5 * std::cos(2 * M_PI * (static_cast<double>(i) + 0.5) / static_cast<double>(n));
			X[i] = _x[_from + i] * w * std::pow(10.0, 3.0 * (static_cast<double>(i) / _rate) / _t60);
		}
		fft.transform(X.data(), false);
		const size_t i0 = static_cast<size_t>(_loHz * static_cast<double>(N) / _rate);
		const size_t i1 = std::min(N / 2, static_cast<size_t>(_hiHz * static_cast<double>(N) / _rate));
		// values a window apart are independent: twice zero-padded and Hann-windowed, every fourth bin
		if (i1 <= i0 || (i1 - i0) / 4 < 40) return 0;
		std::vector<double> P(i1 - i0);
		for (size_t i = i0; i < i1; ++i) P[i - i0] = std::norm(X[i]);
		// the slow trend across the band (the tone) is not texture: each value against the mean around it
		const size_t W = std::max<size_t>(32, P.size() / 6);
		double mean = 0, var = 0;
		std::vector<double> Q(P.size());
		for (size_t i = 0; i < P.size(); ++i)
		{
			const size_t lo = i > W / 2 ? std::min(i - W / 2, P.size() - W) : 0, hi = std::min(P.size(), lo + W);
			double s = 0;
			for (size_t j = lo; j < hi; ++j) s += P[j];
			Q[i] = s > 0 ? P[i] * static_cast<double>(hi - lo) / s : 1.0;
			mean += Q[i];
		}
		mean /= static_cast<double>(Q.size());
		for (double q : Q) var += (q - mean) * (q - mean);
		var /= static_cast<double>(Q.size());
		return mean > 0 ? var / (mean * mean) : 0;
	}

	Analysis analyse(const wav::Audio& _ir, const AnalysisOptions& _opts)
	{
		Analysis a;
		a.rate = _ir.rate;
		a.start = _opts.findOnset ? findStart(_ir) : 0;
		const size_t nch = std::min<size_t>(2, _ir.channels.size());
		const size_t n = _ir.frames() > a.start ? _ir.frames() - a.start : 0;
		std::vector<std::vector<double>> x(nch, std::vector<double>(n));
		for (size_t c = 0; c < nch; ++c)
			for (size_t i = 0; i < n; ++i) x[c][i] = _ir.channels[c][a.start + i];

		// echo density, averaged over the channels
		for (size_t c = 0; c < nch && (_opts.density || _opts.teSec < 0); ++c)
		{
			const auto ned = echoDensity(x[c], _ir.rate, 1.0);
			if (a.ned.empty()) a.ned.assign(ned.size(), 0.0f);
			for (size_t i = 0; i < ned.size(); ++i) a.ned[i] += ned[i] / static_cast<float>(nch);
		}

		if (_opts.teSec >= 0) a.teSec = _opts.teSec;
		else
		{
			// mixing time: where the echo density (smoothed over 5 ms) first reaches 0.9
			a.teSec = _opts.mostMixSec;
			for (size_t i = 5; i < a.ned.size(); ++i)
			{
				double s = 0;
				for (size_t j = i - 5; j < i; ++j) s += a.ned[j];
				if (s / 5 >= 0.9) { a.teSec = static_cast<double>(i) / 1000.0; break; }
			}
			a.teSec = std::clamp(a.teSec, 0.03, _opts.mostMixSec);
		}
		const size_t te = static_cast<size_t>(a.teSec * _ir.rate);

		a.channels.resize(nch);
		a.correlation.fill(1.0);
		forEachBand(x, _ir.rate, [&](int k, const std::vector<std::vector<double>>& b, double fs)
		{
			const double forced = _opts.rangeDb ? (*_opts.rangeDb)[k] : -1;
			for (size_t c = 0; c < nch; ++c) a.channels[c].bands[k] = analyseBand(b[c], fs, bandHz(k), static_cast<size_t>(a.teSec * fs), _opts.noiseFree, forced, _opts.mostRangeDb);
			if (nch < 2) return;
			const BandDecay &l = a.channels[0].bands[k], &r = a.channels[1].bands[k];
			const double seconds = a.valid(k) ? std::min(l.t60, r.t60) * std::min({ 20.0, l.rangeDb, r.rangeDb }) / 60 : 0.1;
			a.correlation[k] = correlationOf(b[0], b[1], static_cast<size_t>(a.teSec * fs), static_cast<size_t>((a.teSec + seconds) * fs));
		});

		// the tail's energy per third octave. The stretch: as long as the longest decay, and short of the IR's last
		// tenth, which is taken for its noise; what that much noise adds over the stretch is taken off
		if (te < n)
		{
			const size_t noiseN = _opts.noiseFree ? 0 : noiseTail(n);
			size_t length = n - te > noiseN ? n - te - noiseN : n - te;
			if (_opts.toneSec > 0) length = std::min(n - te, static_cast<size_t>(_opts.toneSec * _ir.rate));
			else
			{
				double longest = 0;
				for (int k = 0; k < kBands; ++k)
					if (a.valid(k)) longest = std::max(longest, a.t60(k));
				if (longest > 0) length = std::min(length, static_cast<size_t>(longest * _ir.rate));
			}
			a.toneSec = static_cast<double>(length) / _ir.rate;
			for (size_t c = 0; c < nch; ++c)
			{
				ToneArray e = toneEnergies(x[c], _ir.rate, te, length);
				if (noiseN >= 256)
				{
					const ToneArray noise = toneEnergies(x[c], _ir.rate, n - noiseN, noiseN);
					for (int j = 0; j < kToneBands; ++j)
						e[j] = std::max(0.05 * e[j], e[j] - noise[j] * static_cast<double>(length) / static_cast<double>(noiseN));
				}
				a.channels[c].tailEnergy = e;
			}
		}

		if (nch == 2 && te < n) a.tailCorrelation = correlationOf(x[0], x[1], te, te + static_cast<size_t>(0.3 * _ir.rate));
		return a;
	}

	BandArray rangesOf(const Analysis& _target)
	{
		BandArray range{};
		for (int k = 0; k < kBands; ++k)
		{
			range[k] = 1e9;
			for (const auto& c : _target.channels) range[k] = std::min(range[k], c.bands[k].rangeDb);
			if (!_target.valid(k)) range[k] = 20;
		}
		return range;
	}
}
