#pragma once
// The bands everything is measured and set in: octaves for the decay, third octaves for the tone.
#include <array>
#include <cmath>

namespace reverbatim
{
	constexpr int kBands = 10;	// octave bands 31.25 Hz .. 16 kHz
	using BandArray = std::array<double, kBands>;

	inline double bandHz(int _k) { return 31.25 * std::pow(2.0, _k); }
	constexpr int kBand1k = 5;	// the octave at 1 kHz

	// the tone of the tail is set finer than its decay: third octaves, 25 Hz .. 20 kHz
	constexpr int kToneBands = 30;
	using ToneArray = std::array<double, kToneBands>;
	inline double toneHz(int _j) { return 25.0 * std::pow(2.0, _j / 3.0); }
}
