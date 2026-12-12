#pragma once
// What happens to the wet signal after the reverb, whichever one plays (the fitted one or the IR itself):
// low and high cut, stereo width, and ducking under the dry signal. At the defaults it passes bit for bit.
#include <array>
#include <cstddef>

#include "Follower.h"

namespace reverbatim
{
	struct OutputControls
	{
		double lowCutHz = 0;			// 0: off
		double highCutHz = 0;			// 0: off
		double width = 1;				// 0 mono .. 1 as it is .. 2: scales the side, so the mono sum never changes
		double duckDb = 0;				// how far the wet dips while the dry plays
		double duckReleaseSec = 0.3;	// until 90% of the dip is gone
	};

	class OutputStage
	{
	public:
		void prepare(double _rate);
		void set(const OutputControls& _c) { m_target = _c; }	// glides there
		void reset();	// silence, and the controls as they were last set, at once
		// the wet in place; the dry only drives the ducking
		void process(const float* _dryL, const float* _dryR, float* _wetL, float* _wetR, size_t _n);

	private:
		// a 12 dB per octave Butterworth as a state-variable filter: its cutoff can move while it plays
		struct Cut
		{
			bool high = false;
			double hz = 0;
			double blend = 0;	// 0 off (and skipped) .. 1 on
			std::array<double, 2> s1{}, s2{};

			void clear() { s1.fill(0.0); s2.fill(0.0); }
			void process(double _targetHz, double _glide, double _rate, float* const* _io, size_t _n);
		};

		void processWidth(float* _l, float* _r, size_t _n, double _glide);
		void processDuck(const float* _dryL, const float* _dryR, float* _l, float* _r, size_t _n, double _glide);

		double m_rate = 48000;
		OutputControls m_target;
		Cut m_low, m_high;
		double m_width = 1;
		Follower m_follower;
		double m_duckDb = 0, m_gain = 1;
	};
}
