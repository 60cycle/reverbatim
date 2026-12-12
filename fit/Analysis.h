#pragma once
// Measuring an impulse response: per octave band decay (T60), tail level, echo density, stereo correlation.
// The same code measures the IR the user drops in and every render of the model, so whatever bias
// the method has, it has on both sides.
#include <vector>

#include "Model.h"
#include "../core/Wav.h"

namespace reverbatim
{
	struct BandDecay
	{
		bool valid = false;		// enough decay range above the noise to trust t60
		double t60 = 0;			// seconds, regression of the decay curve from te over rangeDb
		double rangeDb = 0;		// decay range the regression used
		double t60Onward = 0;	// of a render measured over a shorter range than it has: the same over all of mostRangeDb. Else t60
		double tailPower = 0;	// mean square per sample at te, from the regression line
		double directPower = 0;	// mean square over [te, te + 50 ms] above the noise (fallback)
		std::vector<float> edcDb;	// Schroeder curve, absolute dB, one value per millisecond from the onset
	};

	struct ChannelAnalysis
	{
		std::array<BandDecay, kBands> bands;
		// energy of the tail per third octave, from te over toneSec, above the noise: what the tail's tone is set by.
		// The whole of it and not the level of the regression line: it is what a held sound takes from the tail
		ToneArray tailEnergy{};
	};

	struct AnalysisOptions
	{
		double teSec = -1;				// < 0: find the mixing time from the echo density
		bool noiseFree = false;			// a render of the model: no noise floor, no truncation
		const BandArray* rangeDb = nullptr;	// use these regression ranges (to measure a render like its target)
		bool findOnset = true;			// false: the signal starts at sample 0
		double mostMixSec = 0.1;		// the mixing time is looked for up to here
		double mostRangeDb = 30;		// the decay is read over as much, where the noise allows
		bool density = true;			// false: no echo density, which takes a while, unless the mixing time is to be found
		double toneSec = -1;			// > 0: the stretch tailEnergy is taken over (to measure a render like its target)
	};

	struct Analysis
	{
		double rate = 0;
		size_t start = 0;		// first sample analysed (shortly before the onset)
		double teSec = 0;		// from the start
		double toneSec = 0;		// the stretch from te that tailEnergy covers
		std::vector<ChannelAnalysis> channels;
		std::vector<float> ned;	// normalized echo density, one value per millisecond from the start
		double tailCorrelation = 1;
		BandArray correlation{};	// the same per octave, over the first 20 dB of its decay; 1 for a mono IR

		// mean over the channels
		double t60(int _band) const;
		double t60Onward(int _band) const;
		bool valid(int _band) const;
	};

	Analysis analyse(const wav::Audio& _ir, const AnalysisOptions& _opts = {});

	// The range each band's decay was measured over, the least of the channels: what a render is measured over to
	// compare the two (AnalysisOptions::rangeDb). 20 dB for a band that could not be measured
	BandArray rangesOf(const Analysis& _target);

	// How noise-like a stretch of tail is in frequency. The decay (_t60) is taken out, and the power spectrum between
	// _loHz and _hiHz is read: of a dense tail its values spread like those of noise, variance = mean^2, and the
	// result is 1. Few modes, standing apart, ring: well above 1. 0 when the stretch holds too few values to tell
	double tailTexture(const std::vector<double>& _x, double _rate, size_t _from, size_t _length, double _t60, double _loHz, double _hiHz);
}
