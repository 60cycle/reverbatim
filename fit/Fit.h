#pragma once
// Fitting a network to an impulse response. No ears and no hand tuning: every step is a measurement.
//  1. measure the IR: onset, mixing time te, decay (T60) per octave band, tail level per third octave and channel
//  2. lay out the network from those numbers (as much delay as the decay is long, so its modes lie as close as a
//     room's; stereo spread from the correlation), and let the early part last until the network has come round
//  3. render the network, measure the render the same way, correct the decay targets and the tone
//     by what is still off, and repeat until it matches. The closest pass is the fit
//  4. the same for other networks: none can be told beforehand to be the one whose decay runs closest to this IR's
#include <array>
#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "Analysis.h"
#include "Model.h"
#include "Tuning.h"

namespace reverbatim
{
	// The version of the fitting. Raise it with every change that gives another fit for the same IR, and make the fits in
	// factory/ anew (factory/README.md): saved fits from an older one are then made again when they are next chosen
	constexpr int kFitterVersion = 4;

	// What a fit has so far, for a picture of it while it runs: the IR's decay per octave once it is measured, then every
	// network tried, with the decay of its best pass, and whether it is still in
	struct FitView
	{
		BandArray target{};					// T60 per octave; all 0 until measured
		std::array<bool, kBands> valid{};	// as Fit::valid
		struct Search
		{
			int id = 0;			// which network: the same all through
			int passes = 0;		// none yet: t60 and score are not there
			BandArray t60{};	// of its best pass so far
			double score = 0;	// of that pass: lower is closer
			bool in = true;		// false once the better half has gone on without it
		};
		std::vector<Search> searches;
	};

	struct FitOptions
	{
		int maxIterations = 10;
		double t60Tolerance = 0.005;	// relative
		double toneToleranceDb = 0.1;
		Tuning tuning;
		int firstStart = 0;	// to try other networks than a fit does: what the tuning is worth must not hang on one
		std::function<void(double _progress, const std::string& _what)> progress;
		std::function<void(const FitView&)> view;	// once measured, and after every pass. On the fitting thread, like progress
		const std::atomic<bool>* cancel = nullptr;
	};

	bool fitImpulseResponse(const wav::Audio& _ir, Fit& _out, std::string& _error, const FitOptions& _opts = {});

	// whether the fit was made from this IR: by its hash, or in a fit without one by the early part, which is a piece of the IR
	bool madeFrom(const Fit& _fit, const wav::Audio& _ir);
}
