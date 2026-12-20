#pragma once
// Graphic EQ, one peaking filter per band (a shelf for the outer two) plus a broadband gain, after Välimäki & Liski,
// "Accurate cascade graphic equalizer", 2017: the bands are designed together, each for what its neighbours add.
// Here by damped least squares on the response itself, which holds for the tens of dB a long delay line needs.
// Used for the attenuation filter in every delay line (Jot's method, octaves) and for the output tone (third octaves).
#include <algorithm>
#include <array>
#include <complex>
#include <vector>

#include "../core/Bands.h"
#include "../core/Simd.h"

namespace reverbatim
{
	struct Biquad
	{
		double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
		std::complex<double> response(double _w) const;
	};

	// A band is designed only where its centre lies well below Nyquist: under this much of the sample rate.
	// Whoever asks for gains has to know which of them it will get
	constexpr double kTopBandOfRate = 0.45;

	// the coefficients only: a GeqBank runs them
	struct Geq
	{
		std::vector<Biquad> sections;
		double gain = 1;
		double responseDb(double _hz, double _rate) const;
	};

	// One designed graphic EQ per lane, all with as many sections, run side by side: a section does every lane in one
	// step, in vectors. Filter after filter would be one long chain of sums, each waiting for the last.
	// What runs is the difference a section makes, e = y - x. For the peaking filters between the two shelves
	// (b1 = a1 and b0 + b2 = 1 + a2) that takes three products instead of five
	template <size_t Lanes, size_t MaxSections>
	class GeqBank
	{
	public:
		// keeps the filter state where the section count matches, and glides there over this many frames: at once, it clicks.
		// It is stable on the way too: a1 and a2 of a stable filter lie in a triangle, and with two points in it the whole
		// line between them. Never allocates
		void setCoefficients(const std::array<Geq, Lanes>& _g, size_t _frames = 0)
		{
			const size_t count = std::min(_g[0].sections.size(), MaxSections);
			const bool other = count != m_count;
			m_count = count;
			if (other) reset();
			for (size_t l = 0; l < Lanes; ++l)
			{
				m_toGain[l] = _g[l].gain;
				for (size_t k = 0; k < m_count; ++k)
				{
					const Biquad& b = _g[l].sections[k];
					Coefficients& s = m_to[k];
					s.c0[l] = b.b0 - 1;
					s.c1[l] = b.b1 - b.a1;
					s.c2[l] = b.b2 - b.a2;
					s.a1[l] = b.a1;
					s.a2[l] = b.a2;
				}
			}
			m_left = std::max<size_t>(1, _frames);
			if (other || !_frames) settle();
		}

		// onto the coefficients that were set, at once
		void settle()
		{
			if (!m_left) return;
			m_left = 0;
			m_gain = m_toGain;
			for (size_t k = 0; k < m_count; ++k) static_cast<Coefficients&>(m_sections[k]) = m_to[k];
		}

		void reset()
		{
			for (auto& s : m_sections) { s.z1.fill(0.0); s.z2.fill(0.0); }
		}

		// _n frames of one value per lane, in place
		void process(double* _x, size_t _n)
		{
			while (m_left > 0 && _n > 0)
			{
				const size_t n = std::min(_n, kGlideStep);
				glide(n);
				filter(_x, n);
				_x += n * Lanes;
				_n -= n;
			}
			filter(_x, _n);
		}

	private:
		// alignas(16) below: no vector lies across two cache lines, which costs a sixth more
		static constexpr size_t kPass = 4;
		static constexpr size_t kGlideStep = 8;	// frames: in steps of 32, what they leave is 20 dB louder
		static constexpr size_t kVectors = std::min<size_t>(Lanes / 2, 4);	// lanes at a time: as many as the registers hold
		static_assert(Lanes % (2 * kVectors) == 0, "whole groups of lanes");
		using Values = std::array<double, Lanes>;
		using Frame = std::array<Double2, kVectors>;

		void filter(double* _x, size_t _n)
		{
			for (size_t lane = 0; lane < Lanes; lane += 2 * kVectors)
			{
				run(lane, _x, _n, [&](Frame& _v)
				{
					for (size_t q = 0; q < kVectors; ++q) _v[q] = _v[q] * Double2::load(&m_gain[lane + 2 * q]);
				});
				// a few sections per pass: with more, a frame waits for the one before it to come out at the end
				for (size_t k = 0; k < m_count; k += kPass)
				{
					Section* const s = &m_sections[k];
					const size_t count = std::min(kPass, m_count - k), last = m_count - 1 - k;
					if (k > 0 && last >= kPass)
						run(lane, _x, _n, [s, lane](Frame& _v) { for (size_t j = 0; j < kPass; ++j) s[j].peak(_v, lane); });
					else
						run(lane, _x, _n, [=](Frame& _v)
						{
							for (size_t j = 0; j < count; ++j)
								if (k + j == 0 || j == last) s[j].shelf(_v, lane);
								else s[j].peak(_v, lane);
						});
				}
			}
		}

		struct Coefficients { alignas(16) Values c0{}, c1{}, c2{}, a1{}, a2{}; };

		struct Section : Coefficients
		{
			using Coefficients::c0, Coefficients::c1, Coefficients::c2, Coefficients::a1, Coefficients::a2;
			alignas(16) Values z1{}, z2{};

			static Double2 at(const Values& _v, size_t _lane) { return Double2::load(_v.data() + _lane); }

			void shelf(Frame& _x, size_t _lane)
			{
				for (size_t q = 0; q < kVectors; ++q)
				{
					const size_t l = _lane + 2 * q;
					const Double2 x = _x[q], e = at(c0, l) * x + at(z1, l);
					(at(c1, l) * x - at(a1, l) * e + at(z2, l)).store(&z1[l]);
					(at(c2, l) * x - at(a2, l) * e).store(&z2[l]);
					_x[q] = x + e;
				}
			}
			void peak(Frame& _x, size_t _lane)	// c1 = 0, c2 = -c0
			{
				for (size_t q = 0; q < kVectors; ++q)
				{
					const size_t l = _lane + 2 * q;
					const Double2 x = _x[q], t = at(c2, l) * x, e = at(z1, l) - t;
					(at(z2, l) - at(a1, l) * e).store(&z1[l]);
					(t - at(a2, l) * e).store(&z2[l]);
					_x[q] = x + e;
				}
			}
		};

		void glide(size_t _n)
		{
			if (_n >= m_left) return settle();
			const double part = static_cast<double>(_n) / static_cast<double>(m_left);
			m_left -= _n;
			auto move = [part](Values& _v, const Values& _to) { for (size_t l = 0; l < Lanes; ++l) _v[l] += part * (_to[l] - _v[l]); };
			move(m_gain, m_toGain);
			for (size_t k = 0; k < m_count; ++k)
			{
				Section& s = m_sections[k];
				const Coefficients& to = m_to[k];
				move(s.c0, to.c0);
				move(s.c1, to.c1);
				move(s.c2, to.c2);
				move(s.a1, to.a1);
				move(s.a2, to.a2);
			}
		}

		template <typename Pass>
		static void run(size_t _lane, double* _x, size_t _n, Pass _pass)
		{
			_x += _lane;
			for (size_t i = 0; i < _n; ++i, _x += Lanes)
			{
				Frame v;
				for (size_t q = 0; q < kVectors; ++q) v[q] = Double2::load(_x + 2 * q);
				_pass(v);
				for (size_t q = 0; q < kVectors; ++q) v[q].store(_x + 2 * q);
			}
		}

		std::array<Section, MaxSections> m_sections;
		alignas(16) Values m_gain{};
		std::array<Coefficients, MaxSections> m_to;	// where they glide to, and in how many frames
		Values m_toGain{};
		size_t m_left = 0;
		size_t m_count = 0;
	};

	// one band per centre (rising, evenly spaced in log frequency: octaves, third octaves), a gain for each;
	// centres too close to Nyquist are left out
	// _limitToUnity: nowhere above the largest target, nor above 0 dB (for filters in a feedback loop)
	Geq designGeq(const std::vector<double>& _centresHz, const std::vector<double>& _gainDb, double _rate, bool _limitToUnity = false);
	Geq designGeq(const BandArray& _gainDb, double _rate, bool _limitToUnity = false);	// the octave bands
}
