#include "Fit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <utility>

#include "../dsp/Reverb.h"
#include "Report.h"

namespace reverbatim
{
	namespace
	{
		// the network alone (no early part): its impulse response, from sample 0
		wav::Audio renderNetwork(const FdnDesign& _d, double _rate, size_t _length)
		{
			wav::Audio out;
			out.rate = _rate;
			out.channels.assign(2, std::vector<float>(_length));
			renderImpulse(designFdn(_d, Controls{}, _rate), out.channels[0].data(), out.channels[1].data(), _length);
			return out;
		}

		// fill bands that could not be measured from their measured neighbours (log frequency)
		void fillInvalid(BandArray& _v, const std::array<bool, kBands>& _valid)
		{
			for (int k = 0; k < kBands; ++k)
			{
				if (_valid[k]) continue;
				int lo = k - 1, hi = k + 1;
				while (lo >= 0 && !_valid[lo]) --lo;
				while (hi < kBands && !_valid[hi]) ++hi;
				if (lo >= 0 && hi < kBands) _v[k] = _v[lo] + (_v[hi] - _v[lo]) * (k - lo) / static_cast<double>(hi - lo);
				else if (lo >= 0) _v[k] = _v[lo];
				else if (hi < kBands) _v[k] = _v[hi];
			}
		}

		// the level of a band's tail: where its decay line stands at te, or, where that cannot be measured, what is there
		double bandPower(const BandDecay& _b, bool _valid) { return _valid ? _b.tailPower : _b.directPower; }
		// the octave band a third octave belongs to: 25, 31.5 and 40 Hz to the first, and so on
		int octaveOf(int _toneBand) { return std::min(_toneBand / 3, kBands - 1); }
		constexpr double kThirdOctaveWidth = 0.2316;	// of its centre: 2^(1/6) - 2^(-1/6)
		constexpr double kLeastOfStrongest = 1e-6;	// no band is taken for more than 60 dB under the strongest
		// the network gets one T60 of delay in all, within these (dsp/Fdn.h sizes its lines for the most)
		constexpr double kMinTotalDelaySec = 0.3, kMaxTotalDelaySec = 3.0;
		constexpr double kMinTrust = 0.02;
		constexpr double kMaxLevelDb = 3;	// the most a pass changes a band's level at the hand-over by way of its decay

		// The lines of another network: their steps uneven, their order another, the sum and the shortest as they were.
		// Drawn by hand (a multiplicative hash): the same for every compiler, so an IR has one fit
		void vary(std::vector<double>& _sec, int _start, double _jitter)
		{
			if (_start == 0) return;
			uint32_t h = 2654435769u * static_cast<uint32_t>(_start);
			auto uniform = [&h]
			{
				h ^= h >> 15; h *= 2246822519u;
				h ^= h >> 13; h *= 3266489917u;
				h ^= h >> 16;
				return static_cast<double>(h) / 4294967296.0;
			};
			double was = 0, is = 0;
			const double shortest = *std::min_element(_sec.begin(), _sec.end());
			for (double& s : _sec)
			{
				if (s == shortest) continue;
				was += s;
				s = std::max(shortest, s * (1 + _jitter * (2 * uniform() - 1)));
				is += s;
			}
			for (double& s : _sec)
				if (s != shortest) s *= was / is;
			for (size_t i = _sec.size() - 1; i > 0; --i) std::swap(_sec[i], _sec[static_cast<size_t>(uniform() * static_cast<double>(i + 1))]);
		}

		// The network's lines, and where it takes over from the IR
		struct Layout
		{
			std::vector<double> delaySec;
			double fadeSec = 0;
			double handSec = 0;	// where the early part ends and the network takes over
		};

		// Lay out the network. Its modes must lie as close together as the tail is to sound like noise and not ring:
		// as many seconds of delay as the decay lasts. A mode is 2.2 / T60 Hz wide and there is one per Hz for every
		// second of delay: that makes two inside the width of one, where Schroeder's 0.15 * T60 leaves them three
		// widths apart, and audibly metallic. The measured texture (tailTexture) confirms it.
		// _mix: the IR measured from its mixing time, where the tail begins
		// _start: 0 has its lines in even steps, the others each differ from that in a way of their own
		Layout layOut(const wav::Audio& _ir, const Analysis& _mix, const Tuning& _tune, int _start)
		{
			Layout l;
			std::vector<double> mid;
			for (int k = kBand1k - 1; k <= kBand1k + 1; ++k)	// 500 Hz .. 2 kHz
				if (_mix.t60(k) > 0) mid.push_back(_mix.t60(k));
			std::sort(mid.begin(), mid.end());
			const double total = std::clamp(_tune.delayPerT60 * (mid.empty() ? 1.0 : mid[mid.size() / 2]), kMinTotalDelaySec, kMaxTotalDelaySec);
			// the longest line several times the shortest: too little, and an octave of the low end has a decay curve
			// of its own here and there (3 times did); and more brings the first line round sooner
			const double r = std::pow(_tune.spread, 1.0 / (kLines - 1));
			double sum = 0;
			for (int i = 0; i < kLines; ++i) sum += std::pow(r, i);
			const double shortest = total / sum;
			for (int i = 0; i < kLines; ++i) l.delaySec.push_back(shortest * std::pow(r, (i * 7) % kLines));	// interleaved
			vary(l.delaySec, _start, _tune.jitter);

			// the network plays nothing before its shortest line has come round, and little that sounds like a tail
			// before several have: the early part lasts about twice the shortest line (half the lines are round by then,
			// and Size can double the lines without opening a gap). Not past what is left of a short IR
			l.fadeSec = std::min(_tune.fadeSec, _mix.teSec / 2);
			const double irSec = static_cast<double>(_ir.frames() - _mix.start) / _ir.rate;
			l.handSec = std::min({ std::max(_mix.teSec, _tune.handLines * shortest + l.fadeSec), kMaxEarlySec, std::max(_mix.teSec, irSec - 0.1) });
			return l;
		}

		// The IR from the hand-over on: the tail the network is to play, and what it is judged against
		struct Target
		{
			Analysis tail;
			std::array<bool, kBands> valid{};	// measured from the hand-over
			std::array<bool, kBands> known{};	// or at least from the mixing time
			BandArray t60{};
			BandArray range{};	// what a render is measured over, to be measured like the tail
			std::array<BandArray, 2> power{};	// per channel and octave: where the decay line stands at the hand-over
			std::array<ToneArray, 2> energy{};	// per channel and third octave: of the whole tail
			std::array<bool, kBands> shaped{};	// the octaves whose third octaves are set one by one
		};

		bool measureTarget(const wav::Audio& _ir, const Analysis& _mix, double _handSec, const Tuning& _tune, Target& _t, std::string& _error)
		{
			AnalysisOptions fromHand;
			fromHand.teSec = _handSec;
			fromHand.density = false;
			fromHand.mostRangeDb = _tune.rangeDb;
			_t.tail = _handSec > _mix.teSec + 0.5 / _ir.rate ? analyse(_ir, fromHand) : _mix;
			const Analysis& target = _t.tail;

			// a band that has sunk into the noise by the hand-over (a short decay) keeps the decay it showed from the
			// mixing time: most of its tail is in the early part, and what is left goes on at that rate
			int nKnown = 0;
			_t.range = rangesOf(target);
			for (int k = 0; k < kBands; ++k)
			{
				_t.valid[k] = target.valid(k);
				_t.known[k] = _t.valid[k] || _mix.valid(k);
				nKnown += _t.known[k] ? 1 : 0;
				_t.t60[k] = (_t.valid[k] ? target : _mix).t60(k);
			}
			if (nKnown < 3) { _error = "the IR decays too little above its noise to measure"; return false; }
			fillInvalid(_t.t60, _t.known);

			// the level of the tail per channel (a mono IR plays the same on both sides). Per octave: where the decay
			// line stands at the hand-over, so that the decay curves lie on each other. Inside an octave, per third
			// octave: the energy of the whole tail, which is what a held sound takes from it
			double strongest = 0, strongestE = 0;
			for (int c = 0; c < 2; ++c)
			{
				const auto& ch = target.channels[std::min<size_t>(c, target.channels.size() - 1)];
				for (int k = 0; k < kBands; ++k) strongest = std::max(strongest, _t.power[c][k] = bandPower(ch.bands[k], _t.valid[k]));
				_t.energy[c] = ch.tailEnergy;
				for (double v : _t.energy[c]) strongestE = std::max(strongestE, v);
			}
			if (strongest <= 0 || strongestE <= 0) { _error = "the IR has no tail to fit"; return false; }
			for (int c = 0; c < 2; ++c)
			{
				for (auto& v : _t.power[c]) v = std::max(v, strongest * kLeastOfStrongest);
				for (auto& v : _t.energy[c]) v = std::max(v, strongestE * kLeastOfStrongest);
			}

			// Which octaves get their third octaves set one by one. A stretch of decaying noise B Hz wide holds about
			// B * tau values of its own (tau the decay's time constant, T60 / 13.8): few of them, and its energy is that
			// of the handful of modes that fell in it, in this IR and differently in the network, not a level of the
			// room's. From toneValues up it is set (with 8, the energy is within about 1.5 dB); below, the octave moves as one
			for (int k = 0; k < kBands; ++k) _t.shaped[k] = kThirdOctaveWidth * toneHz(3 * k) * _t.t60[k] / (6 * std::log(10.0)) >= _tune.toneValues;
			return true;
		}

		// One pass: a network, the render of it measured, and what is still off.
		struct Pass
		{
			FdnDesign design;
			std::vector<double> bridge;				// what the early part adds to it (Fit::bridge)
			Analysis model;							// the two together
			BandArray t60Step{};					// log of wanted / measured
			std::array<ToneArray, 2> toneStep{};	// dB
			BandArray widthStep{};					// of the correlation
			double score = 0;						// all of it in one number: 5% of decay counts as much as 1 dB of level or 0.1 of correlation
			double worstT60 = 0, worstTone = 0;		// relative, and dB
		};

		// what is still off in a pass: its steps, its score and the worst of each
		void judge(Pass& _now, const Target& _t, double _rate, const Tuning& _tune)
		{
			// under 100 Hz an octave holds a handful of modes: it counts for less
			auto weight = [&_tune](double _hz) { return _hz < 100 ? _tune.lowWeight : 1.0; };
			for (int k = 0; k < kBands; ++k)
			{
				// a band in the noise by the hand-over keeps the decay it has: there is nothing to hold the model's against
				// Where the IR ends early or sinks into noise, its decay is known from the first 10 or 20 dB, and the network is to go
				// on from there at that rate. Corrected by that stretch alone it would not: in the bass a few modes make up the
				// slope of a short stretch, and the rest of the tail would pay for what those few do. So both count
				const double m = std::sqrt(_now.model.t60(k) * _now.model.t60Onward(k));
				if (!_t.valid[k] || m <= 0) continue;
				const double ratio = std::clamp(_t.t60[k] / m, 0.5, 2.0);
				_now.t60Step[k] = std::log(ratio);
				_now.worstT60 = std::max(_now.worstT60, std::abs(ratio - 1));
				_now.score += weight(bandHz(k)) * std::pow(_tune.t60Weight * _now.t60Step[k] / 0.05, 2);
			}
			for (int k = 0; k < kBands; ++k)
			{
				if (!_t.known[k]) continue;
				_now.widthStep[k] = _t.tail.correlation[k] - _now.model.correlation[k];
				_now.score += weight(bandHz(k)) * std::pow(_tune.widthWeight * _now.widthStep[k] / 0.1, 2);
			}
			for (int c = 0; c < 2; ++c)
			{
				// the octave's level, and around it the shape of its three third octaves (their mean taken off)
				BandArray level{}, shapeMean{};
				ToneArray shape{};
				for (int k = 0; k < kBands; ++k)
				{
					const double pm = std::max(bandPower(_now.model.channels[c].bands[k], _t.valid[k]), 1e-30);
					level[k] = 10.0 * std::log10(_t.power[c][k] / pm);
				}
				// only the bands the tone filter has at this rate: one it cannot move must not hold the others back
				BandArray members{};
				for (int j = 0; j < kToneBands; ++j)
				{
					if (toneHz(j) >= kTopBandOfRate * _rate) continue;
					if (_t.shaped[octaveOf(j)]) shape[j] = 10.0 * std::log10(_t.energy[c][j] / std::max(_now.model.channels[c].tailEnergy[j], 1e-30));
					shapeMean[octaveOf(j)] += shape[j];
					members[octaveOf(j)] += 1;
				}
				for (int j = 0; j < kToneBands; ++j)
				{
					const int k = octaveOf(j);
					if (toneHz(j) >= kTopBandOfRate * _rate) continue;
					_now.toneStep[c][j] = std::clamp(level[k] + shape[j] - shapeMean[k] / members[k], -40.0, 40.0);
					_now.worstTone = std::max(_now.worstTone, std::abs(_now.toneStep[c][j]) * weight(toneHz(j)));
					_now.score += weight(toneHz(j)) * std::pow(_now.toneStep[c][j], 2) / 6;	// six to an octave, over both channels
				}
			}
		}

		// with REVERBATIM_DEBUG set: a pass, as numbers
		void print(const Pass& _now, int _it, bool _better)
		{
			if (!std::getenv("REVERBATIM_DEBUG")) return;
			std::fprintf(stderr, "pass %d: worst T60 %.2f %%, worst tone %.2f dB, score %.3f%s\n  t60 model ", _it + 1, 100 * _now.worstT60, _now.worstTone, _now.score, _better ? "" : " (worse)");
			for (int k = 0; k < kBands; ++k) std::fprintf(stderr, "%7.2f", _now.model.t60(k));
			std::fprintf(stderr, "\n  t60 dsgn  ");
			for (int k = 0; k < kBands; ++k) std::fprintf(stderr, "%7.2f", _now.design.t60[k]);
			std::fprintf(stderr, "\n  tone L   ");
			for (int j = 0; j < kToneBands; ++j) std::fprintf(stderr, "%6.1f", _now.design.toneDb[0][j]);
			std::fprintf(stderr, "\n  step L   ");
			for (int j = 0; j < kToneBands; ++j) std::fprintf(stderr, "%6.1f", _now.toneStep[0][j]);
			std::fprintf(stderr, "\n");
		}

		// How far the next pass goes.
		// A band whose correction changes sign has been pushed too far (neighbours move it too, and the outer bands
		// are shelves that answer more than their own stretch): it goes on at half the pace, and picks up again
		// while the sign holds. The same for the decay: a low band can step back and forth past its target.
		// And not every decay can be had: next to an octave that rings much longer, what spills over from there is all that is
		// heard of a band after a while, however short its own decay. Pushed on and on it would take the others with it.
		// So every pass starts from the best one so far, and one that came out worse is tried again with smaller steps
		struct Pace
		{
			std::array<ToneArray, 2> tone{}, lastTone{};
			BandArray t60{}, lastT60{};
			double trust = 1;

			Pace()
			{
				for (auto& p : tone) p.fill(1.0);
				t60.fill(1.0);
			}

			void better(const Pass& _now)
			{
				auto keepPace = [](double& _pace, double& _last, double _step)
				{
					_pace = _step * _last < 0 ? 0.5 * _pace : std::min(1.0, 1.5 * _pace);
					_last = _step;
				};
				for (int k = 0; k < kBands; ++k) keepPace(t60[k], lastT60[k], _now.t60Step[k]);
				for (int c = 0; c < 2; ++c)
					for (int j = 0; j < kToneBands; ++j) keepPace(tone[c][j], lastTone[c][j], _now.toneStep[c][j]);
				trust = std::min(1.0, 2 * trust);
			}

			void worse() { trust *= 0.35; }
		};

		// the network to try next: the best one so far, each band a step closer
		FdnDesign nextDesign(const Pass& _best, const Pace& _pace, double _handSec)
		{
			FdnDesign d = _best.design;
			for (int k = 0; k < kBands; ++k)
			{
				// in decays per second, which is what the level at the hand-over goes by: 60 dB * handSec / T60. The tone makes
				// up for that in the same step: left to the next pass, the level would be one pass behind the decay all the way
				const double from = 1 / d.t60[k], most = kMaxLevelDb / (60 * _handSec);
				const double to = std::clamp(from * std::exp(-_pace.trust * _pace.t60[k] * _best.t60Step[k]), from - most, from + most);
				d.t60[k] = std::clamp(1 / std::max(to, 1e-6), 0.02, 60.0);
			}
			for (int k = 0; k < kBands; ++k) d.correlation[k] = std::clamp(d.correlation[k] + _pace.trust * _best.widthStep[k], -0.98, 0.98);
			for (int c = 0; c < 2; ++c)
				for (int j = 0; j < kToneBands; ++j)
				{
					const int k = octaveOf(j);
					const double lost = 60 * _handSec * (1 / d.t60[k] - 1 / _best.design.t60[k]);
					d.toneDb[c][j] = std::clamp(d.toneDb[c][j] + _pace.trust * _pace.tone[c][j] * _best.toneStep[c][j] + lost, -90.0, 90.0);
				}
			return d;
		}

		// the fit: the early part of the IR as it is, and the closest network
		Fit makeFit(const wav::Audio& _ir, const Layout& _layout, const Target& _t, const Pass& _best, int _passes)
		{
			const size_t start = _t.tail.start, te = static_cast<size_t>(_layout.handSec * _ir.rate);
			const size_t end = _best.bridge.empty() ? te : std::min(_ir.frames() - start, te + static_cast<size_t>(kBridgeStepSec * static_cast<double>(_best.bridge.size() - 1) * _ir.rate));
			Fit f;
			f.rate = _ir.rate;
			f.onsetSec = static_cast<double>(start) / _ir.rate;
			f.teSec = _layout.handSec;
			f.fadeSec = _layout.fadeSec;
			for (int c = 0; c < 2; ++c)
			{
				const auto& src = _ir.channels[std::min<size_t>(c, _ir.channels.size() - 1)];
				f.early[c].assign(src.begin() + static_cast<long>(start), src.begin() + static_cast<long>(start + end));
			}
			f.bridge = _best.bridge;
			f.fdn = _best.design;
			f.targetT60 = _t.t60;
			for (int k = 0; k < kBands; ++k) f.modelT60[k] = _best.model.t60(k);
			f.valid = _t.known;
			f.targetCorrelation = _t.tail.tailCorrelation;
			f.iterations = _passes;
			f.irHash = wav::hash(_ir);
			f.fitter = kFitterVersion;
			return f;
		}

		// What the network falls short of the IR after the hand-over, as the gain the IR is to go on with (Fit::bridge).
		// _net and _ir: the network from its first sample, and the IR from its onset
		std::vector<double> bridgeOver(const wav::Audio& _net, const wav::Audio& _ir, size_t _start, double _handSec, double _least)
		{
			const double rate = _ir.rate, irSec = static_cast<double>(_ir.frames() - _start) / rate;
			const int steps = static_cast<int>((std::min(kMaxEarlySec, 0.9 * irSec) - _handSec) / kBridgeStepSec);
			const long half = static_cast<long>(0.01 * rate);
			if (steps < 4) return {};
			// the energy of 20 ms, the bass held back: it would count for all of it, and is the least certain
			auto energy = [half](const std::vector<float>& _x, long _at)
			{
				double e = 0;
				for (long i = std::max(1L, _at - half); i < std::min(static_cast<long>(_x.size()), _at + half); ++i)
				{
					const double d = _x[static_cast<size_t>(i)] - 0.9 * _x[static_cast<size_t>(i - 1)];
					e += d * d;
				}
				return e;
			};
			// the part of the power that is missing. It can only become less: neighbours that go up are taken together
			struct Run { double sum; int n; };
			std::vector<Run> runs;
			for (int i = 0; i < steps; ++i)
			{
				const long at = static_cast<long>((_handSec + i * kBridgeStepSec) * rate);
				double missing = 0;
				for (size_t c = 0; c < 2; ++c)
				{
					const double want = energy(_ir.channels[std::min(c, _ir.channels.size() - 1)], static_cast<long>(_start) + at);
					missing += want > 0 ? 0.5 * std::max(-1.0, 1 - energy(_net.channels[c], at) / want) : 0;
				}
				runs.push_back({ missing, 1 });
				while (runs.size() > 1 && runs[runs.size() - 2].sum * runs.back().n < runs.back().sum * runs[runs.size() - 2].n)
				{
					const Run last = runs.back();
					runs.pop_back();
					runs.back().sum += last.sum;
					runs.back().n += last.n;
				}
			}
			std::vector<double> gain;
			for (const Run& r : runs)
				for (int i = 0; i < r.n; ++i) gain.push_back(r.sum / r.n > _least ? std::sqrt(r.sum / r.n) : 0);
			for (int i = 0; i < 4; ++i) gain[gain.size() - 1 - static_cast<size_t>(i)] *= i / 4.0;	// out, and not cut off
			while (gain.size() > 1 && gain[gain.size() - 2] == 0) gain.pop_back();
			return gain.size() > 1 ? gain : std::vector<double>{};
		}

		// One network on its way to the target, pass by pass
		class Search
		{
		public:
			Search(const wav::Audio& _ir, const Target& _t, const Layout& _layout, const FitOptions& _opts) : m_ir(&_ir), m_t(&_t), m_opts(&_opts), m_rate(_ir.rate), m_handSec(_layout.handSec)
			{
				m_next.delaySec = _layout.delaySec;
				m_next.t60 = _t.t60;
				m_next.theta = std::asin(std::clamp(_t.tail.tailCorrelation, -1.0, 1.0)) / 2;
				m_next.correlation.assign(_t.tail.correlation.begin(), _t.tail.correlation.end());

				// every render is as long as the tail, and measured like it
				double longest = 0;
				for (double v : _t.t60) longest = std::max(longest, v);
				m_length = static_cast<size_t>(m_handSec * m_rate) + static_cast<size_t>(std::min(longest * 1.05 + 0.05, 20.0) * m_rate);
			}

			void pass()
			{
				AnalysisOptions o;
				o.teSec = m_handSec;
				o.noiseFree = true;
				o.rangeDb = &m_t->range;
				o.findOnset = false;
				o.density = false;
				o.mostRangeDb = m_opts->tuning.rangeDb;
				o.toneSec = m_t->tail.toneSec;
				Pass now;
				now.design = m_next;
				wav::Audio net = renderNetwork(m_next, m_rate, m_length);
				now.bridge = m_bridge;
				const size_t hand = static_cast<size_t>(m_handSec * m_rate), start = m_t->tail.start;
				for (size_t c = 0; c < 2 && !now.bridge.empty(); ++c)
				{
					const auto& ir = m_ir->channels[std::min(c, m_ir->channels.size() - 1)];
					const size_t until = std::min({ net.frames(), ir.size() - start, hand + static_cast<size_t>(kBridgeStepSec * static_cast<double>(now.bridge.size()) * m_rate) });
					for (size_t i = hand; i < until; ++i) net.channels[c][i] += static_cast<float>(bridgeGain(now.bridge, static_cast<double>(i - hand) / m_rate) * ir[start + i]);
				}
				now.model = analyse(net, o);
				judge(now, *m_t, m_rate, m_opts->tuning);
				const bool better = m_first || now.score < m_best.score;
				m_first = false;
				print(now, m_passes, better);
				++m_passes;
				m_done = now.worstT60 <= m_opts->t60Tolerance && now.worstTone <= m_opts->toneToleranceDb;
				if (better)
				{
					m_pace.better(now);
					m_best = std::move(now);
				}
				else m_pace.worse();
				m_done = m_done || m_pace.trust < kMinTrust;
				if (!m_done) m_next = nextDesign(m_best, m_pace, m_handSec);
			}

			// Once the network is right: what it lacks while it builds up, and then a few passes more, as that adds to its level.
			// Measured once and not in every pass: with the bridge for a part of its level the network would be turned
			// down, and fall short of the IR by more, pass after pass
			bool build()
			{
				m_bridge = bridgeOver(renderNetwork(m_best.design, m_rate, static_cast<size_t>((kMaxEarlySec + 0.05) * m_rate)), *m_ir, m_t->tail.start, m_handSec, m_opts->tuning.bridgeLeast);
				if (m_bridge.empty()) return false;
				m_next = m_best.design;
				m_pace = Pace();
				m_first = true;
				m_done = false;
				return true;
			}

			bool done() const { return m_done; }
			int passes() const { return m_passes; }
			const Pass& best() const { return m_best; }

		private:
			const wav::Audio* m_ir;
			const Target* m_t;
			const FitOptions* m_opts;
			double m_rate, m_handSec;
			size_t m_length = 0;
			FdnDesign m_next;
			std::vector<double> m_bridge;
			Pass m_best;
			Pace m_pace;
			bool m_first = true;
			int m_passes = 0;
			bool m_done = false;
		};

		constexpr int kFirstPasses = 3, kMorePasses = 2, kBridgePasses = 5;

		// for the progress: what the search below takes at most
		int passesInAll(int _starts, int _most)
		{
			int all = 0, until = kFirstPasses, before = 0;
			for (; _starts > 1; _starts = (_starts + 1) / 2, before = until, until += kMorePasses) all += _starts * (until - before);
			return all + std::max(1, _most - before) + kBridgePasses;
		}
	}

	bool fitImpulseResponse(const wav::Audio& _ir, Fit& _out, std::string& _error, const FitOptions& _opts)
	{
		auto report = [&](double _p, const std::string& _what) { if (_opts.progress) _opts.progress(_p, _what); };
		auto cancelled = [&] { return _opts.cancel && _opts.cancel->load(); };

		if (_ir.channels.empty() || _ir.rate < 8000) { _error = "no audio"; return false; }
		report(0.0, "measuring the IR");
		const double rate = _ir.rate;
		AnalysisOptions fromMixing;	// where the tail begins
		fromMixing.mostMixSec = _opts.tuning.mostMixSec;
		fromMixing.mostRangeDb = _opts.tuning.rangeDb;
		const Analysis mix = analyse(_ir, fromMixing);
		if (_ir.frames() < mix.start + static_cast<size_t>((mix.teSec + 0.1) * rate)) { _error = "the IR is too short (it needs at least 0.15 s)"; return false; }

		const Layout layout = layOut(_ir, mix, _opts.tuning, 0);	// the others differ in their lines only
		Target target;
		if (!measureTarget(_ir, mix, layout.handSec, _opts.tuning, target, _error)) return false;

		const int starts = std::max(1, static_cast<int>(std::lround(_opts.tuning.starts)));
		std::vector<Search> searches;
		for (int i = 0; i < starts; ++i) searches.emplace_back(_ir, target, layOut(_ir, mix, _opts.tuning, _opts.firstStart + i), _opts);

		FitView view;
		view.target = target.t60;
		view.valid = target.known;
		std::vector<size_t> shown;	// per search: its place in view.searches
		for (int i = 0; i < starts; ++i)
		{
			view.searches.push_back({ i, 0, {}, 0, true });
			shown.push_back(static_cast<size_t>(i));
		}
		auto show = [&] { if (_opts.view) _opts.view(view); };
		show();

		// A few passes for each, and the better half goes on, until one is left. Slope, level and width come out right for any of
		// them: they are told apart by what is heard of each, held against the IR another way than the passes do (Match.h)
		int done = 0;
		const int all = passesInAll(starts, _opts.maxIterations);
		auto run = [&](size_t _i, int _until)
		{
			Search& s = searches[_i];
			while (!s.done() && s.passes() < _until)
			{
				if (cancelled()) return false;
				report(0.1 + 0.85 * std::min(1.0, static_cast<double>(done++) / all), "matching, pass " + std::to_string(done));
				s.pass();
				FitView::Search& v = view.searches[shown[_i]];
				v.passes = s.passes();
				for (int k = 0; k < kBands; ++k) v.t60[k] = s.best().model.t60(k);
				v.score = s.best().score;
				show();
			}
			return true;
		};
		std::unique_ptr<Reference> reference;
		int until = kFirstPasses;
		while (searches.size() > 1)
		{
			for (size_t i = 0; i < searches.size(); ++i)
				if (!run(i, until)) { _error = "cancelled"; return false; }
			report(0.1 + 0.85 * std::min(1.0, static_cast<double>(done) / all), "comparing the networks");	// takes a while: no passes meanwhile
			if (!reference) reference = std::make_unique<Reference>(_ir, layout.handSec);
			std::vector<std::pair<double, size_t>> order;
			for (size_t i = 0; i < searches.size(); ++i)
			{
				if (cancelled()) { _error = "cancelled"; return false; }
				const Fit f = makeFit(_ir, layout, target, searches[i].best(), 0);
				order.push_back({ reference->compare(renderImpulse(*buildDesign(f, Controls{}, rate), f.onsetSec, _ir.frames())).match.total(), i });
			}
			std::sort(order.begin(), order.end());
			std::vector<Search> better;
			std::vector<size_t> betterShown;
			for (size_t i = 0; i < (searches.size() + 1) / 2; ++i)
			{
				better.push_back(std::move(searches[order[i].second]));
				betterShown.push_back(shown[order[i].second]);
			}
			for (auto& v : view.searches) v.in = false;
			for (size_t i : betterShown) view.searches[i].in = true;
			searches = std::move(better);
			shown = std::move(betterShown);
			show();
			until += kMorePasses;
		}
		Search& best = searches.front();
		if (!run(0, _opts.maxIterations) || (best.build() && !run(0, best.passes() + kBridgePasses))) { _error = "cancelled"; return false; }

		_out = makeFit(_ir, layout, target, best.best(), best.passes());
		// how close it came, kept with it for the UI and the CLI: measured like the networks above, so a fit of one network has it too
		report(0.97, "how close it came");
		if (!reference) reference = std::make_unique<Reference>(_ir, layout.handSec);
		_out.match = reference->compare(renderImpulse(*buildDesign(_out, Controls{}, rate), _out.onsetSec, _ir.frames())).match;
		report(1.0, "done");
		return true;
	}

	bool madeFrom(const Fit& _fit, const wav::Audio& _ir)
	{
		if (!_fit.irHash.empty()) return _fit.irHash == wav::hash(_ir);
		if (_ir.channels.empty() || _fit.empty() || std::abs(_fit.rate - _ir.rate) > 0.5) return false;
		const size_t start = static_cast<size_t>(std::llround(_fit.onsetSec * _fit.rate));
		for (size_t c = 0; c < 2; ++c)
		{
			const auto& src = _ir.channels[std::min(c, _ir.channels.size() - 1)];
			const auto& early = _fit.early[c];
			if (start + early.size() > src.size() || !std::equal(early.begin(), early.end(), src.begin() + static_cast<long>(start))) return false;
		}
		return true;
	}
}
