#pragma once
// The late reverb: a 16-line feedback delay network with Hadamard mixing, one graphic-EQ
// attenuation filter per line (the decay per band follows the line's length: Jot's method),
// an allpass diffuser on the input and a graphic-EQ tone filter per output (third octaves).
// A recording can do none of what a network can while it rings: change its size and decay, move, climb in pitch,
// make way for what is played, be held. So every control glides to where it is set, and none of them clicks.
#include <array>
#include <cmath>
#include <vector>

#include "FdnDesign.h"
#include "Geq.h"

namespace reverbatim
{
	struct Controls
	{
		double size = 1;		// 0.5 .. 2: scales the delay lines
		double decay = 1;		// 0.25 .. 4: scales the decay time of every band
		double lowDecay = 1;	// 0.5 .. 2: scales the decay of the bass: all of it up to 125 Hz, none from 1 kHz
		double damping = 0;		// -0.5 .. 0.5: decay above 1 kHz times (1 - damping) per octave
		double modRateHz = 0.6;
		double modDepthMs = 0;	// 0 keeps the fit exact
		double shimmer = 0;		// 0 .. 1: how much of the tail climbs an octave with every pass
		bool freeze = false;

		bool operator==(const Controls& _o) const
		{
			return size == _o.size && decay == _o.decay && lowDecay == _o.lowDecay && damping == _o.damping && modRateHz == _o.modRateHz
				&& modDepthMs == _o.modDepthMs && shimmer == _o.shimmer && freeze == _o.freeze;
		}
	};

	constexpr int kLines = 16;
	constexpr int kDiffusers = 4;
	// the fit lays out one T60 of delay in all (at most 3 s: kMaxTotalDelaySec in fit/Fit.cpp), the longest line
	// 0.12 of it; Size doubles that
	constexpr double kMaxDelaySec = 0.72;
	constexpr double kMaxEarlySec = 0.25;	// the longest early part

	// an FdnDesign with the controls applied, at one sample rate
	struct FdnRuntime
	{
		double rate = 48000;
		std::array<double, kLines> delay{};	// samples
		std::array<Geq, kLines> atten;
		std::array<Geq, 2> tone;
		double cosT = M_SQRT1_2, sinT = M_SQRT1_2;
		bool perOctave = false;	// the stereo spread by width, else by cosT and sinT
		std::array<Geq, 2> width;	// of the outputs' sum and difference
		double modDepth = 0;	// samples
		double modRate = 0.6;	// Hz
		double shimmer = 0;
		bool shifted = true;	// false: without what Shimmer adds, only with what it takes away
		double t60 = 1;			// at 1 kHz: what Shorten goes by
		bool hold = false;		// frozen: the lines lose nothing (the input is muted by the Reverb)
	};

	FdnRuntime designFdn(const FdnDesign& _d, const Controls& _c, double _rate);
	BandArray effectiveT60(const FdnDesign& _d, const Controls& _c);	// the decay targets after the controls
	double longestT60(const FdnDesign& _d, const Controls& _c);	// the longest of them

	class Fdn
	{
	public:
		void prepare(double _rate);
		void setDesign(const FdnRuntime& _rt);	// keeps the state and glides there: no allocation once prepared
		void settle();	// onto the design that was set, at once: for when nothing plays
		void reset();	// silence, and settled
		// Loss on top of the design's, reached at the end of the next process(): as much again as the 1 kHz octave has, times this.
		// The same for every octave, the way people and curtains take from a room
		void setExtraLoss(double _times) { m_lossTarget = _times; }
		void process(const float* _in, float* _outL, float* _outR, size_t _n);

	private:
		struct Allpass
		{
			std::vector<double> buf;
			size_t len = 1, pos = 0;
			double process(double _x, double _g)
			{
				const double d = buf[pos];
				const double v = _x + _g * d;
				buf[pos] = v;
				if (++pos >= len) pos = 0;
				return d - _g * v;
			}
		};

		static constexpr size_t kBlock = 32;	// frames at a time, fewer when the shortest line is shorter than that
		using Lanes = std::array<double, kLines>;

		void processBlock(const float* _in, float* _outL, float* _outR, size_t _n);
		void startFade();
		void updateBlock();
		bool modulated() const { return m_modDepth > 0 || m_depthTarget > 0; }
		void readLines(const Lanes& _delay, double* _x, size_t _n) const;
		void readLinesModulated(size_t _n);
		void fadeLines(size_t _n);
		void shimmer(size_t _n);
		void loseMore(size_t _n);
		void holdLines(size_t _n);

		size_t m_block = 1;
		std::array<std::vector<float>, kLines> m_buf;
		size_t m_mask = 0, m_write = 0;
		GeqBank<kLines, kBands> m_atten;
		GeqBank<2, kToneBands> m_tone;
		double m_cosT = M_SQRT1_2, m_sinT = M_SQRT1_2;
		bool m_perOctave = false;
		GeqBank<2, kBands> m_width;
		std::array<Allpass, kDiffusers> m_diff;
		alignas(16) std::array<double, kBlock * kLines> m_x{}, m_v{}, m_old{};	// frame by frame: out of the lines, after the filters, and out of the lines as long as they were

		// Size: the lines are read at both lengths and crossfaded. Not at equal power: in the loop that could add to what comes
		// round in step. A length that is set meanwhile waits until the fade is over
		double m_rate = 48000;
		Lanes m_delay{}, m_delayOld{}, m_delayTarget{};	// samples, whole numbers. m_delay[0] = 0: no design yet
		size_t m_fadeLen = 1, m_fadeLeft = 0;

		// the modulation: one slow sine per line, as a point turning on the unit circle
		double m_modDepth = 0, m_depthTarget = 0;	// samples
		Lanes m_sin{}, m_cos{}, m_turnSin{}, m_turnCos{}, m_apPrev{}, m_apOld{};

		// Shimmer: in a few of the lines, part of what comes out is read at twice the speed, an octave up, and the mixing brings
		// it into all of them. Two taps run up the line, each from a grain further back than its end to its end, and fade into
		// each other: the windows add up to one, and each sample is read as often as it would be without. So neither that nor
		// a part of it in place of as much of the line ever gives back more than went in.
		// It gives back less, though: the parts are different signals, so their powers add, not their amplitudes, and a long
		// tail would lose a third of its length. That is made up for, but not in the bass: below a grain or so per period the
		// octave up is in step with the line itself. Above, what is added only ever climbs, and is gone at the top:
		// what stays at its pitch comes round no louder than it was, so no setting makes the network grow
		static constexpr int kShimmerLines = 4;
		struct Climb
		{
			std::array<size_t, 2> at{}, delay{};	// per tap: how far into its grain, and the line's length when that began
			double blend = 0, makeUp = 0;	// makeUp: gain on top of 1
			double low = 0;	// the bass, which gets none
		};
		std::array<Climb, kShimmerLines> m_climb;
		std::vector<double> m_window;	// of a grain
		double m_shimmer = 0, m_shimmerTarget = 0;
		bool m_shifted = true;

		// Shorten: a gain per line on top of its filter
		double m_t60 = 1, m_loss = 0, m_lossTarget = 0;
		Lanes m_lossGain{};

		// Freeze: a line takes the loss at its end, for the whole way through. What is in it when Freeze is pressed
		// is due only the part it has come, so the loss goes out over one length of the line, and comes back
		// the same way. Switched at once, the tail would jump up by a pass of loss (3 to 5 dB)
		bool m_holding = false;
		Lanes m_hold{};	// 0 decays .. 1 holds
	};

	// offline: what the network alone plays of one impulse, from sample 0
	void renderImpulse(const FdnRuntime& _rt, float* _outL, float* _outR, size_t _n);
}
