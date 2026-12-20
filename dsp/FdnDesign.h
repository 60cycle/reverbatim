#pragma once
// What the network is to play, in units that do not depend on the sample rate (seconds, Hz, dB):
// the part of a fit that the reverb is built from.
#include <array>
#include <cmath>
#include <vector>

#include "../core/Bands.h"

namespace reverbatim
{
	struct FdnDesign
	{
		std::vector<double> delaySec;	// one per line, before the Size control
		BandArray t60{};				// decay targets handed to the attenuation filters (corrected by the fit)
		// output tone per channel: kToneBands third octaves, or kBands octaves in a fit made before there were those
		std::array<std::vector<double>, 2> toneDb{ std::vector<double>(kToneBands, 0.0), std::vector<double>(kToneBands, 0.0) };
		std::vector<double> toneCentresHz() const
		{
			std::vector<double> hz(toneDb[0].size());
			for (size_t j = 0; j < hz.size(); ++j) hz[j] = hz.size() == kBands ? bandHz(static_cast<int>(j)) : toneHz(static_cast<int>(j));
			return hz;
		}
		double theta = M_PI / 4;		// stereo: L = cos*o1 + sin*o2, R = sin*o1 + cos*o2
		// the correlation of the two sides per octave: a room is nearly mono in the bass and wide above.
		// Empty in a fit made before there was one: theta then, the same for every octave
		std::vector<double> correlation;
	};
}
