#pragma once
// How close a model is to its IR, measured another way than the passes of a fit do. They correct until their own numbers
// agree (Analysis.h: octaves, regression lines), so those say little about what they do not look at. Here the sound itself is
// compared, stretch by stretch, and every number is in the same unit: the difference two recordings of one room would
// show. 1 is as close as a second take, 2 is twice as far off. A tail is noise, and two takes of it are never the same.
// The fitter chooses among networks by it, and reverbatim-tune among fitters
#include <vector>

#include "../core/Wav.h"

namespace reverbatim
{
	struct Match
	{
		double tone = 0;	// level per third octave, side and 10 dB of decay: tone, decay and the shape of the decay in one
		double handOver = 0;	// level per octave and side in the first 90 ms after the network takes over
		double stereo = 0;	// correlation of the two sides per octave: how wide, and where in frequency
		double density = 0;	// echo density after the hand-over
		double ringing = 0;	// 0: rings no more than the IR, or than noise. 1 for every 0.1 of texture above that
		double toneDb = 0;	// the mean |difference| behind tone
		int cells = 0;		// how many levels tone was taken from: none, and there is no match to speak of

		// all of it in one number
		double total() const;
		// total() in words: "very close" and the like, for a user who does not want the numbers
		static const char* say(double _total);
		// the part furthest off, by its name in the UI; empty when all of them are as close as a second take
		const char* furthest() const;
	};

	// An IR to hold models against: measured once, for as many of them as there are
	class MatchTarget
	{
	public:
		// from _fromSec after _start on (the sample the IR begins at)
		MatchTarget(const wav::Audio& _ir, size_t _start, double _fromSec);
		// tone, handOver and stereo. _start: the sample the model begins at
		Match against(const wav::Audio& _model, size_t _start) const;

	private:
		// a stretch of one side of a band: its energy, and how far off that of another take would be
		struct Stretch
		{
			int side = 0;
			size_t from = 0, to = 0;	// in samples of the band, which has a rate of its own
			double energy = 0, expectedDb = 0;
		};
		struct Band
		{
			double lo = 0, hi = 0;
			std::vector<Stretch> stretches;
			size_t end = 0;		// the correlation is taken up to here; 0: it has none
			double correlation = 0, expectedCorrelation = 0;
		};
		double m_rate = 0;
		size_t m_frames = 0;
		double m_fromSec = 0;
		std::vector<Band> m_thirds, m_octaves;
	};
}
