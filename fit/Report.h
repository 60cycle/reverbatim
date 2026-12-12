#pragma once
// How close a model is to its IR, in numbers: decay time and decay curve per band, echo density,
// how dense the tail is in frequency (ringing), stereo correlation of the tail. The CLI prints it, the tests check it, the UI draws it.
#include <algorithm>
#include <cmath>
#include <string>

#include "Analysis.h"
#include "Match.h"

namespace reverbatim
{
	struct BandReport
	{
		bool valid = false;
		double targetT60 = 0, modelT60 = 0, t60ErrorPct = 0;
		double edcErrorDb = 0;	// mean |difference| of the decay curves from te down rangeDb
		double rangeDb = 0;
		// how far two takes of the same room would differ: an octave of noise decaying with time
		// constant tau has about B*tau independent values (B the bandwidth): 4.34 / sqrt(B * tau) dB.
		// That is the typical difference; two takes are up to 1.5 times as far apart (the tests measure it)
		double spreadDb = 0;
		// how the tail sounds in frequency: 1 like noise (a room), higher the more single modes ring out of it.
		// 0: too narrow a band or too short a decay to tell
		double targetTexture = 0, modelTexture = 0;
		double edcToleranceDb(double _floorDb) const { return std::max(_floorDb, 1.5 * spreadDb); }
	};

	struct Report
	{
		double teSec = 0;
		std::array<BandReport, kBands> bands;
		double nedError = 0;	// mean |difference| of the echo density, te .. te + 0.5 s
		double targetCorrelation = 1, modelCorrelation = 1;
		double worstT60ErrorPct = 0, worstEdcErrorDb = 0;
		double targetTexture = 0, modelTexture = 0;	// mean of the bands that have one
		Match match;	// all of the above is the fitter's own way of measuring. This is another

		std::string text() const;
		// T60 within _t60Pct in every measurable band, decay curves within max(_edcDb, what two takes differ by)
		bool passes(double _t60Pct, double _edcDb) const
		{
			for (const auto& b : bands)
				if (b.valid && (std::abs(b.t60ErrorPct) > _t60Pct || b.edcErrorDb > b.edcToleranceDb(_edcDb))) return false;
			return true;
		}
	};

	// How close, for the user: one line with the number and what it means; _detail adds what it is made of. Empty when not measured
	std::string matchText(const Match& _m, bool _detail);

	// An IR, measured once, to compare models with. It keeps a reference to the IR.
	// _teSec: where the tail is taken to begin, from the onset: a fit's hand-over (its teSec), since that is where
	// its network takes over from the IR itself. < 0: the mixing time
	class Reference
	{
	public:
		explicit Reference(const wav::Audio& _target, double _teSec = -1);
		// the model is measured like the target: same te, same regression range per band
		Report compare(const wav::Audio& _model, bool _modelNoiseFree = true) const;

	private:
		const wav::Audio& m_target;
		Analysis m_t;
		BandArray m_range;
		MatchTarget m_match;
	};

	inline Report compare(const wav::Audio& _target, const wav::Audio& _model, bool _modelNoiseFree = true, double _teSec = -1)
	{
		return Reference(_target, _teSec).compare(_model, _modelNoiseFree);
	}
}
