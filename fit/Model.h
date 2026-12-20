#pragma once
// What a fit is: everything the reverb needs, in units that do not depend on the sample rate
// (seconds, Hz, dB), plus the early part of the IR, which plays as it was recorded.
#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include "../core/Bands.h"
#include "../core/Json.h"
#include "../dsp/FdnDesign.h"
#include "Match.h"

namespace reverbatim
{
	constexpr double kBridgeStepSec = 0.005;

	// the gain of a bridge, _sec after the network takes over
	inline double bridgeGain(const std::vector<double>& _bridge, double _sec)
	{
		const double x = std::max(0.0, _sec) / kBridgeStepSec;
		const size_t i = static_cast<size_t>(x);
		return i + 1 < _bridge.size() ? _bridge[i] + (x - static_cast<double>(i)) * (_bridge[i + 1] - _bridge[i]) : 0;
	}

	struct Fit
	{
		std::string name;			// the IR's file name, for the UI
		std::string factory;		// the id of the space that comes with the plugin, empty for the user's own
		std::string irHash;			// wav::hash of the IR it was made from; empty in a fit from before there was one
		int fitter = 0;				// the kFitterVersion that made it; 0 likewise
		double rate = 48000;		// rate the early part is stored at
		double onsetSec = 0;		// silence before the IR starts: the default pre-delay
		double teSec = 0.05;		// where the early part ends and the network takes over
		double fadeSec = 0.02;		// crossfade length ending at teSec
		std::array<std::vector<float>, 2> early;	// the IR from its onset, teSec long and the bridge
		// A network needs a while to build up. Until it has, the early part goes on past teSec, as loud as the network falls short:
		// its gain from there on, every kBridgeStepSec, down to 0. Empty: it ends at teSec
		std::vector<double> bridge;
		FdnDesign fdn;

		// measured, for the UI and the report
		BandArray targetT60{}, modelT60{};
		std::array<bool, kBands> valid{};
		double targetCorrelation = 1;
		int iterations = 0;
		Match match;	// how close the fit comes to its IR (Match.h). cells 0: not measured, in a fit from before

		bool empty() const { return early[0].empty(); }
	};

	// The number in a fit's "format": raised when a Reverbatim from before could not read what this one writes
	constexpr int kFitFormat = 1;

	json::Value toJson(const Fit& _f);
	bool fromJson(const json::Value& _v, Fit& _f);
}
