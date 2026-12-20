#pragma once
// Synthetic impulse responses with a known answer, for the tests and the CLI.
//  bandNoise: noise decaying with a chosen T60 per third octave (not the analysis' octave bands),
//             a direct sound, sparse early reflections, a noise floor
//  refNetwork: a reverb of another design (8 lines, random orthogonal matrix, one-pole damping)
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <functional>
#include <random>

#include "../core/Fft.h"
#include "../core/Math.h"
#include "../core/Wav.h"

namespace reverbatim::synth
{
	// The same seed must give the same IR everywhere. std::mt19937 does, but what the standard library's distributions
	// make of it is up to each compiler: these are the ones the IRs are drawn with
	class Random
	{
	public:
		explicit Random(uint32_t _seed) : m_rng(_seed) {}
		double uniform()	// 0 .. 1, without the 1
		{
			const double lo = static_cast<double>(m_rng()), hi = static_cast<double>(m_rng());
			return std::min((lo + hi * 4294967296.0) / 18446744073709551616.0, 1.0 - 1e-16);
		}
		int integer(int _min, int _max)	// both included
		{
			return _min + static_cast<int>((static_cast<uint64_t>(m_rng()) * static_cast<uint64_t>(_max - _min + 1)) >> 32);
		}
		double normal()	// mean 0, variance 1 (Marsaglia's polar method: two at a time)
		{
			if (m_have) { m_have = false; return m_next; }
			double x, y, r;
			do
			{
				x = 2 * uniform() - 1;
				y = 2 * uniform() - 1;
				r = x * x + y * y;
			} while (r > 1 || r == 0);
			const double f = std::sqrt(-2 * std::log(r) / r);
			m_next = x * f;
			m_have = true;
			return y * f;
		}

	private:
		std::mt19937 m_rng;
		double m_next = 0;
		bool m_have = false;
	};

	struct NoiseSpec
	{
		double rate = 48000;
		double seconds = 3.5;
		std::function<double(double)> t60 = [](double _hz)	// a hall: long lows, short highs
		{
			const double o = std::log2(std::max(_hz, 20.0) / 1000.0);
			if (o <= -2) return 2.4;
			if (o <= 0) return 2.4 - 0.25 * (o + 2);
			return std::max(0.35, 1.9 - 0.35 * o);
		};
		double correlation = 0.25;
		double tailDb = -18;	// tail level against the direct sound
		double noiseFloorDb = -85;
		uint32_t seed = 1;
	};

	inline wav::Audio bandNoise(const NoiseSpec& _s)
	{
		const size_t n = static_cast<size_t>(_s.seconds * _s.rate);
		const size_t N = nextPow2(n);
		Random rng(_s.seed);
		wav::Audio out;
		out.rate = _s.rate;
		out.channels.assign(2, std::vector<float>(n, 0.0f));

		std::vector<double> n1(n), n2(n);
		for (size_t i = 0; i < n; ++i) { n1[i] = rng.normal(); n2[i] = rng.normal(); }
		const double rho = _s.correlation;
		std::array<std::vector<double>, 2> src = { n1, std::vector<double>(n) };
		for (size_t i = 0; i < n; ++i) src[1][i] = rho * n1[i] + std::sqrt(1 - rho * rho) * n2[i];

		const double startSec = 0.005;
		const double tail = std::pow(10.0, _s.tailDb / 20);
		Fft<double> fft(N);
		// third-octave bands, 20 Hz .. 20 kHz, cos^2 masks summing to one
		const int bands = 31;
		auto centre = [](int _j) { return 20.0 * std::pow(2.0, _j / 3.0); };
		for (int c = 0; c < 2; ++c)
		{
			std::vector<std::complex<double>> X(N);
			for (size_t i = 0; i < n; ++i) X[i] = src[c][i];
			fft.transform(X.data(), false);
			std::vector<std::complex<double>> Y(N);
			for (int j = 0; j < bands; ++j)
			{
				for (size_t i = 0; i <= N / 2; ++i)
				{
					const double hz = static_cast<double>(i) * _s.rate / static_cast<double>(N);
					const double pos = std::log2(std::max(hz, 1e-3) / 20.0) * 3.0;
					double m = 0;
					if (pos <= 0) m = j == 0 ? 1 : 0;
					else if (pos >= bands - 1) m = j == bands - 1 ? 1 : 0;
					else
					{
						const int lo = static_cast<int>(std::floor(pos));
						const double x = pos - lo;
						if (j == lo) m = std::cos(M_PI / 2 * x) * std::cos(M_PI / 2 * x);
						else if (j == lo + 1) m = std::sin(M_PI / 2 * x) * std::sin(M_PI / 2 * x);
					}
					Y[i] = X[i] * m;
					if (i && i < N / 2) Y[N - i] = X[N - i] * m;
				}
				fft.transform(Y.data(), true);
				const double t60 = _s.t60(centre(j));
				for (size_t i = 0; i < n; ++i)
				{
					const double t = static_cast<double>(i) / _s.rate - startSec;
					if (t < 0) continue;
					const double ramp = std::min(1.0, t / 0.02);	// the tail fades in over 20 ms
					out.channels[c][i] += static_cast<float>(Y[i].real() * tail * ramp * std::pow(10.0, -3.0 * t / t60));
				}
			}
		}

		// direct sound and a few early reflections
		const size_t direct = static_cast<size_t>(startSec * _s.rate);
		for (int c = 0; c < 2; ++c) out.channels[c][direct] += 1.0f;
		for (int r = 0; r < 10; ++r)
		{
			const size_t at = direct + static_cast<size_t>((0.003 + 0.035 * rng.uniform()) * _s.rate);
			const double sign = rng.uniform() < 0.5 ? -1 : 1;	// on its own: which factor is drawn first is up to the compiler
			const float a = static_cast<float>(sign * (0.2 + 0.4 * rng.uniform()));
			out.channels[r % 2][at] += a;
			out.channels[(r + 1) % 2][std::min(n - 1, at + 7 + static_cast<size_t>(rng.uniform() * 20))] += 0.7f * a;
		}
		const double floor = std::pow(10.0, _s.noiseFloorDb / 20);
		for (auto& ch : out.channels)
			for (auto& v : ch) v += static_cast<float>(floor * rng.normal());
		return out;
	}

	inline wav::Audio refNetwork(double _rate = 48000, double _seconds = 3.0, uint32_t _seed = 7, double _noiseFloorDb = -90)
	{
		constexpr int N = 8;
		Random rng(_seed);

		// random orthogonal matrix by Gram-Schmidt
		double A[N][N];
		for (auto& row : A)
			for (auto& v : row) v = rng.normal();
		for (int i = 0; i < N; ++i)
		{
			for (int j = 0; j < i; ++j)
			{
				double d = 0;
				for (int k = 0; k < N; ++k) d += A[i][k] * A[j][k];
				for (int k = 0; k < N; ++k) A[i][k] -= d * A[j][k];
			}
			double nn = 0;
			for (int k = 0; k < N; ++k) nn += A[i][k] * A[i][k];
			for (int k = 0; k < N; ++k) A[i][k] /= std::sqrt(nn);
		}

		// Jot's one-pole damping: 2.2 s at DC, 0.5 s at Nyquist
		const double t60dc = 2.2, t60ny = 0.5, alpha = t60ny / t60dc;
		int m[N];
		double gain[N], pole[N], state[N] = {};
		std::vector<std::vector<double>> buf(N);
		for (int i = 0; i < N; ++i)
		{
			m[i] = rng.integer(static_cast<int>(0.015 * _rate), static_cast<int>(0.052 * _rate));
			buf[i].assign(static_cast<size_t>(m[i]), 0.0);
			gain[i] = std::pow(10.0, -3.0 * m[i] / (t60dc * _rate));
			pole[i] = std::log(10.0) / 4 * std::log10(gain[i]) * (1 - 1 / (alpha * alpha));
		}
		const size_t n = static_cast<size_t>(_seconds * _rate);
		wav::Audio out;
		out.rate = _rate;
		out.channels.assign(2, std::vector<float>(n, 0.0f));
		std::vector<size_t> pos(N, 0);
		const size_t direct = static_cast<size_t>(0.004 * _rate);
		for (size_t t = 0; t < n; ++t)
		{
			double y[N];
			for (int i = 0; i < N; ++i)
			{
				const double x = buf[i][pos[i]];
				state[i] = gain[i] * (1 - pole[i]) * x + pole[i] * state[i];
				y[i] = state[i];
			}
			double l = 0, r = 0;
			for (int i = 0; i < N; ++i) { l += (i % 2 ? 0.3 : -0.3) * y[i]; r += (i % 3 ? 0.3 : -0.3) * y[i]; }
			const double in = t == direct ? 1.0 : 0.0;
			for (int i = 0; i < N; ++i)
			{
				double v = 0;
				for (int k = 0; k < N; ++k) v += A[i][k] * y[k];
				buf[i][pos[i]] = v + in * (i % 2 ? 0.5 : -0.5);
				if (++pos[i] >= static_cast<size_t>(m[i])) pos[i] = 0;
			}
			out.channels[0][t] = static_cast<float>(l + in);
			out.channels[1][t] = static_cast<float>(r + in);
		}
		const double floor = std::pow(10.0, _noiseFloorDb / 20);
		for (auto& ch : out.channels)
			for (auto& v : ch) v += static_cast<float>(floor * rng.normal());
		return out;
	}
}
