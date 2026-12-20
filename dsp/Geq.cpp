#include "Geq.h"

#include <algorithm>
#include <cmath>

namespace reverbatim
{
	namespace
	{
		constexpr double kPrototypeDb = 17.0;
		constexpr double kMaxSectionDb = 60.0;	// no section asked for more: its shape stops meaning anything
		constexpr double kGainPenalty = 1e-5;	// on a band's gain squared, against the fit's error squared (dB): only breaks ties
		constexpr double kBandwidthGain = 0.4;	// gain at the band edges, as a share of the band's gain (dB)

		// peaking filter with gain _gDb at _w0 and _gbDb at the edges of bandwidth _B (Orfanidis / Välimäki)
		Biquad peaking(double _gDb, double _w0, double _B)
		{
			Biquad b;
			if (std::abs(_gDb) < 1e-9) return b;
			const double G = std::pow(10.0, _gDb / 20), GB = std::pow(10.0, kBandwidthGain * _gDb / 20);
			const double beta = std::tan(_B / 2) * std::sqrt(std::abs(GB * GB - 1)) / std::sqrt(std::abs(G * G - GB * GB));
			const double c = std::cos(_w0);
			b.b0 = (1 + G * beta) / (1 + beta);
			b.b1 = -2 * c / (1 + beta);
			b.b2 = (1 - G * beta) / (1 + beta);
			b.a1 = -2 * c / (1 + beta);
			b.a2 = (1 - beta) / (1 + beta);
			return b;
		}

		// RBJ shelves (slope 1) for the outer bands: flat beyond them, so nothing above the top band
		// or below the bottom one is left uncontrolled
		Biquad shelf(double _gDb, double _w0, bool _high)
		{
			Biquad b;
			if (std::abs(_gDb) < 1e-9) return b;
			const double A = std::pow(10.0, _gDb / 40), c = std::cos(_w0), al = std::sin(_w0) / 2 * std::sqrt(2.0), sa = 2 * std::sqrt(A) * al;
			double b0, b1, b2, a0, a1, a2;
			if (_high)
			{
				b0 = A * ((A + 1) + (A - 1) * c + sa);
				b1 = -2 * A * ((A - 1) + (A + 1) * c);
				b2 = A * ((A + 1) + (A - 1) * c - sa);
				a0 = (A + 1) - (A - 1) * c + sa;
				a1 = 2 * ((A - 1) - (A + 1) * c);
				a2 = (A + 1) - (A - 1) * c - sa;
			}
			else
			{
				b0 = A * ((A + 1) - (A - 1) * c + sa);
				b1 = 2 * A * ((A - 1) - (A + 1) * c);
				b2 = A * ((A + 1) - (A - 1) * c - sa);
				a0 = (A + 1) + (A - 1) * c + sa;
				a1 = -2 * ((A - 1) + (A + 1) * c);
				a2 = (A + 1) + (A - 1) * c - sa;
			}
			b.b0 = b0 / a0; b.b1 = b1 / a0; b.b2 = b2 / a0; b.a1 = a1 / a0; b.a2 = a2 / a0;
			return b;
		}

		double magDb(const Biquad& _b, double _w) { return 20.0 * std::log10(std::abs(_b.response(_w)) + 1e-300); }

		// (M^T M + l I) g = M^T t
		std::vector<double> leastSquares(const std::vector<std::vector<double>>& _M, const std::vector<double>& _t, double _lambda)
		{
			const size_t rows = _M.size(), cols = _M[0].size();
			std::vector<std::vector<double>> A(cols, std::vector<double>(cols + 1, 0.0));
			for (size_t i = 0; i < cols; ++i)
			{
				for (size_t j = 0; j < cols; ++j)
				{
					double s = 0;
					for (size_t r = 0; r < rows; ++r) s += _M[r][i] * _M[r][j];
					A[i][j] = s + (i == j ? _lambda : 0.0);
				}
				double s = 0;
				for (size_t r = 0; r < rows; ++r) s += _M[r][i] * _t[r];
				A[i][cols] = s;
			}
			for (size_t c = 0; c < cols; ++c)
			{
				size_t p = c;
				for (size_t r = c + 1; r < cols; ++r)
					if (std::abs(A[r][c]) > std::abs(A[p][c])) p = r;
				std::swap(A[c], A[p]);
				if (std::abs(A[c][c]) < 1e-300) continue;
				for (size_t r = 0; r < cols; ++r)
				{
					if (r == c) continue;
					const double f = A[r][c] / A[c][c];
					for (size_t k = c; k <= cols; ++k) A[r][k] -= f * A[c][k];
				}
			}
			std::vector<double> g(cols);
			for (size_t c = 0; c < cols; ++c) g[c] = std::abs(A[c][c]) < 1e-300 ? 0.0 : A[c][cols] / A[c][c];
			return g;
		}

		// One graphic EQ being designed: the gains of its bands, found together by least squares on the response they give.
		class GeqDesigner
		{
		public:
			// _bands: which of the centres, and their gains, are designed: at least two
			GeqDesigner(const std::vector<double>& _centresHz, const std::vector<double>& _gainDb, std::vector<size_t> _bands, double _rate, bool _limitToUnity)
				: m_centresHz(_centresHz), m_bands(std::move(_bands)), m_count(m_bands.size()), m_rate(_rate), m_limitToUnity(_limitToUnity)
			{
				m_ratio = std::pow(_centresHz[m_bands[m_count - 1]] / _centresHz[m_bands[0]], 1.0 / static_cast<double>(m_count - 1));	// 2 for octaves
				m_w0.resize(m_count);
				m_bw.resize(m_count);
				for (size_t i = 0; i < m_count; ++i)
				{
					m_w0[i] = 2 * M_PI * _centresHz[m_bands[i]] / _rate;
					m_bw[i] = std::min((m_ratio - 1 / m_ratio) * m_w0[i], 0.9 * M_PI);	// from one neighbour's centre to the other's
				}
				m_edge = std::sqrt(m_ratio);

				// evaluated at the centres (what counts), between them and beyond the outer ones (lighter: keep it smooth)
				point(m_w0[0] / m_ratio, _gainDb[m_bands[0]], 0.3, false);
				for (size_t i = 0; i < m_count; ++i)
				{
					point(m_w0[i], _gainDb[m_bands[i]], 1.0, true);
					if (i + 1 < m_count) point(std::sqrt(m_w0[i] * m_w0[i + 1]), 0.5 * (_gainDb[m_bands[i]] + _gainDb[m_bands[i + 1]]), 0.3, false);
				}
				point(std::min(m_w0[m_count - 1] * m_edge, 0.97 * M_PI), _gainDb[m_bands[m_count - 1]], 0.3, false);

				// the broadband gain takes the level and is not part of the fit: left free, least squares likes a deep cut
				// everywhere that the bands boost back, with ripple. In a feedback loop it is the least attenuation asked
				// for, so the bands only cut; elsewhere the mean
				for (size_t k : m_bands)
				{
					m_base += _gainDb[k] / static_cast<double>(m_count);
					m_maxTarget = std::max(m_maxTarget, _gainDb[k]);
				}
				if (_limitToUnity) m_base = m_maxTarget;

				m_g.assign(m_count + 1, 0.0);
				m_g[m_count] = m_base;
				m_sec.resize(m_count);
			}

			Geq design()
			{
				startLinear();
				solveToCentres();
				Geq out = build();
				if (m_limitToUnity) holdUnderCeiling(out);
				return out;
			}

		private:
			struct Point
			{
				double w, target, weight;
				bool centre;
				bool ceiling;	// one-sided: only a response above the target counts
				double aim;		// what the least squares is asked for: the target, later pushed past what it missed
			};

			void point(double _w, double _t, double _wt, bool _centre) { m_pts.push_back({ _w, _t, _wt, _centre, false, _t }); }

			// band 0 is a low shelf turning at its upper edge, the top band a high shelf at its lower one
			Biquad filter(size_t _k, double _g) const
			{
				if (_k == 0) return shelf(_g, m_w0[0] * m_edge, false);
				if (_k == m_count - 1) return shelf(_g, m_w0[m_count - 1] / m_edge, true);
				return peaking(_g, m_w0[_k], m_bw[_k]);
			}

			void sectionDb(size_t _k, double _g, std::vector<double>& _out) const
			{
				const Biquad b = filter(_k, _g);
				_out.resize(m_pts.size());
				for (size_t r = 0; r < m_pts.size(); ++r) _out[r] = magDb(b, m_pts[r].w);
			}

			// the response at the points with these gains: kept, with each section's part of it, for what follows
			void response(const std::vector<double>& _g)
			{
				for (size_t k = 0; k < m_count; ++k) sectionDb(k, _g[k], m_sec[k]);
				m_resp.assign(m_pts.size(), _g[m_count]);
				for (size_t k = 0; k < m_count; ++k)
					for (size_t r = 0; r < m_pts.size(); ++r) m_resp[r] += m_sec[k][r];
			}

			double miss(size_t _r) const	// weighted
			{
				const Point& p = m_pts[_r];
				if (p.ceiling && m_resp[_r] <= p.aim) return 0.0;
				return (p.aim - m_resp[_r]) * p.weight;
			}

			// the error, and a little for the band gains themselves: of two designs that fit, the one with the smaller gains
			double cost(const std::vector<double>& _g) const
			{
				double c = 0;
				for (size_t r = 0; r < m_pts.size(); ++r) c += miss(r) * miss(r);
				for (size_t k = 0; k < m_count; ++k) c += kGainPenalty * _g[k] * _g[k];
				return c;
			}

			// start: the linear design, every band with the shape it has at the prototype gain
			void startLinear()
			{
				const size_t R = m_pts.size();
				std::vector<std::vector<double>> M(R, std::vector<double>(m_count, 0.0));
				std::vector<double> t(R);
				for (size_t k = 0; k < m_count; ++k)
				{
					sectionDb(k, kPrototypeDb, m_tmp);
					for (size_t r = 0; r < R; ++r) M[r][k] = m_tmp[r] / kPrototypeDb * m_pts[r].weight;
				}
				for (size_t r = 0; r < R; ++r) t[r] = (m_pts[r].target - m_base) * m_pts[r].weight;
				const std::vector<double> lin = leastSquares(M, t, 1e-4);
				for (size_t k = 0; k < m_count; ++k) m_g[k] = std::clamp(lin[k], -kMaxSectionDb, kMaxSectionDb);
			}

			// then least squares on the real thing: a band's shape changes with its gain, so each step is taken along
			// the slope at the gains as they are, and kept only if it comes closer (Levenberg-Marquardt). A step that
			// would not is shortened: large gains, where the shapes change fast, cannot run away
			void solve()
			{
				response(m_g);
				double best = cost(m_g), mu = 1e-3;
				for (int pass = 0; pass < 30 && best > 1e-9; ++pass)
				{
					const size_t R = m_pts.size();
					std::vector<std::vector<double>> J(R + m_count, std::vector<double>(m_count, 0.0));
					std::vector<double> res(R + m_count, 0.0);
					for (size_t k = 0; k < m_count; ++k)
					{
						const double h = 0.01;
						sectionDb(k, m_g[k] + h, m_tmp);
						for (size_t r = 0; r < R; ++r) J[r][k] = (m_tmp[r] - m_sec[k][r]) / h * m_pts[r].weight;
					}
					for (size_t r = 0; r < R; ++r)
					{
						res[r] = miss(r);
						if (m_pts[r].ceiling && res[r] == 0) std::fill(J[r].begin(), J[r].end(), 0.0);	// under its ceiling: free
					}
					for (size_t k = 0; k < m_count; ++k)
					{
						J[R + k][k] = std::sqrt(kGainPenalty);
						res[R + k] = -std::sqrt(kGainPenalty) * m_g[k];
					}
					bool stepped = false, done = false;
					for (int tries = 0; tries < 8 && !stepped; ++tries)
					{
						const std::vector<double> step = leastSquares(J, res, mu);
						std::vector<double> cand = m_g;
						for (size_t k = 0; k < m_count; ++k) cand[k] = std::clamp(cand[k] + step[k], -kMaxSectionDb, kMaxSectionDb);
						response(cand);
						const double c = cost(cand);
						if (c < best)
						{
							stepped = true;
							done = best - c < 1e-7 * (1 + best);
							m_g = cand;
							best = c;
							mu = std::max(1e-6, mu / 3);
						}
						else mu *= 5;
					}
					if (!stepped || done) break;
				}
				response(m_g);
			}

			// how far the response is off at the centres, after solve()
			double worstCentre() const
			{
				double w = 0;
				for (size_t r = 0; r < m_pts.size(); ++r)
					if (m_pts[r].centre) w = std::max(w, std::abs(m_pts[r].target - m_resp[r]));
				return w;
			}

			// the centres are what counts (the points between them only keep the curve smooth): aim past what they
			// missed and solve again, as long as that brings them closer
			void solveToCentres()
			{
				solve();
				for (int pass = 0; pass < 4; ++pass)
				{
					const double before = worstCentre();
					if (before < 0.02) break;
					const std::vector<double> keepG = m_g;
					const std::vector<Point> keepPts = m_pts;
					for (size_t r = 0; r < m_pts.size(); ++r)
						if (m_pts[r].centre) m_pts[r].aim += m_pts[r].target - m_resp[r];
					solve();
					if (worstCentre() >= before)
					{
						m_g = keepG;
						m_pts = keepPts;
						response(m_g);
						break;
					}
				}
			}

			Geq build() const
			{
				Geq q;
				q.gain = std::pow(10.0, m_g[m_count] / 20);
				// always one section per band, so a redesign keeps the filter state
				for (size_t k = 0; k < m_count; ++k) q.sections.push_back(filter(k, m_g[k]));
				return q;
			}

			// In a feedback loop nothing may decay slower than the slowest band (and nothing may pass above unity),
			// also between the points the design looked at. Where the response comes out above that ceiling, the
			// place becomes a point of the design with the ceiling as its target, and the design is solved again:
			// the other bands stay where they are (lowering the whole filter instead would shorten every band)
			void holdUnderCeiling(Geq& _out)
			{
				const double ceiling = std::min(0.0, m_maxTarget);
				// a decay 10% longer than the slowest band's is let pass: the bands are as wide as they are. Below the
				// bottom band, where the low shelf levels out under anything heard, twice as long. Holding the response
				// tighter than the bands can follow would end in the last resort below, at the cost of every band
				const double lowest = m_centresHz[m_bands[0]] / m_edge;
				auto limitAt = [&](double _hz) { return _hz < lowest ? 0.5 * ceiling : ceiling / 1.1; };
				const int N = 240;
				auto hzAt = [&](int _i) { return std::min(5.0 * std::pow(0.5 * m_rate / 5.0, _i / static_cast<double>(N)), 0.5 * m_rate); };
				double over = 0;	// the most by which the response is above its limit
				for (int round = 0; round < 4; ++round)
				{
					std::vector<double> fine(N + 1);
					over = 0;
					for (int i = 0; i <= N; ++i) over = std::max(over, (fine[i] = _out.responseDb(hzAt(i), m_rate)) - limitAt(hzAt(i)));
					if (over <= 0 || round == 3) break;
					for (int i = 0; i <= N; ++i)
					{
						const bool peak = (i == 0 || fine[i] >= fine[i - 1]) && (i == N || fine[i] >= fine[i + 1]);
						if (peak && fine[i] > limitAt(hzAt(i))) m_pts.push_back({ 2 * M_PI * hzAt(i) / m_rate, limitAt(hzAt(i)), 1.0, false, true, limitAt(hzAt(i)) });
					}
					solveToCentres();
					_out = build();
				}
				if (over > 0) _out.gain *= std::pow(10.0, -over / 20);	// the last resort
			}

			const std::vector<double>& m_centresHz;
			const std::vector<size_t> m_bands;
			const size_t m_count;	// of bands
			const double m_rate;
			const bool m_limitToUnity;
			double m_ratio = 2, m_edge = 1;	// from one centre to the next, and to the edge between them
			std::vector<double> m_w0, m_bw;
			std::vector<Point> m_pts;
			double m_base = 0, m_maxTarget = -1e9;
			std::vector<double> m_g;	// one gain per band (dB), and the broadband gain last
			std::vector<std::vector<double>> m_sec;	// each section's response at the points
			std::vector<double> m_resp, m_tmp;
		};
	}

	std::complex<double> Biquad::response(double _w) const
	{
		const std::complex<double> z1 = std::polar(1.0, -_w), z2 = z1 * z1;
		return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
	}

	double Geq::responseDb(double _hz, double _rate) const
	{
		const double w = 2 * M_PI * _hz / _rate;
		double db = 20.0 * std::log10(gain);
		for (const auto& s : sections) db += magDb(s, w);
		return db;
	}

	Geq designGeq(const BandArray& _gainDb, double _rate, bool _limitToUnity)
	{
		std::vector<double> hz(kBands);
		for (int k = 0; k < kBands; ++k) hz[k] = bandHz(k);
		return designGeq(hz, std::vector<double>(_gainDb.begin(), _gainDb.end()), _rate, _limitToUnity);
	}

	Geq designGeq(const std::vector<double>& _centresHz, const std::vector<double>& _gainDb, double _rate, bool _limitToUnity)
	{
		// bands well below Nyquist only
		std::vector<size_t> bands;
		for (size_t k = 0; k < _centresHz.size() && k < _gainDb.size(); ++k)
			if (_centresHz[k] < kTopBandOfRate * _rate) bands.push_back(k);
		if (bands.size() < 2) return Geq{};
		return GeqDesigner(_centresHz, _gainDb, std::move(bands), _rate, _limitToUnity).design();
	}
}
