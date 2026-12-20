#pragma once
// The whole reverb: pre-delay, then the early part of the IR (convolution) and the network.
// Before te the network's own output is taken back out of the convolution, so up to te - fade the
// result is the IR exactly; across the fade it hands over to the network, and after te it is the network.
#include <algorithm>
#include <cmath>
#include <memory>

#include "Convolver.h"
#include "Fdn.h"
#include "Follower.h"
#include "PreDelay.h"
#include "../core/Wav.h"
#include "../fit/Model.h"

namespace reverbatim
{
	struct Design
	{
		double rate = 0;
		FdnRuntime fdn;
		Convolver::Kernel early;	// the IR, faded out (equal power) up to teSec, and its bridge
		Convolver::Kernel fdnEarly;	// the network, taken back out but for what fades in
		float wetGain = 1;	// for the mix: set by the host from wetGain(), the same whatever the controls
	};

	// not realtime: allocates, renders the network's first te seconds
	std::shared_ptr<Design> buildDesign(const Fit& _fit, const Controls& _c, double _rate);

	// the gain that brings the wet signal to the loudness of the dry one: one over the RMS of the fit's
	// impulse response at the default controls (energy, mean of the two sides). Not realtime: renders it
	double wetGain(const Fit& _fit, double _rate);

	// equal power, so the loudness holds across the mix once the wet is at the level of the dry
	inline void mixGains(float _mix, float& _dry, float& _wet)
	{
		const float m = std::clamp(_mix, 0.0f, 1.0f);
		_dry = m >= 1 ? 0.0f : std::cos(m * static_cast<float>(M_PI / 2));
		_wet = m <= 0 ? 0.0f : std::sin(m * static_cast<float>(M_PI / 2));
	}

	class Reverb
	{
	public:
		void prepare(double _rate, double _maxEarlySec = kMaxEarlySec);
		// the design must stay alive while it is set. While it plays, everything glides to it
		void setDesign(const Design* _d);
		void setPredelay(double _sec) { m_pre.set(_sec); }
		void setLevels(float _early, float _late) { m_earlyGain = _early; m_lateTarget = _late; m_conv.setGains(_early, _late); }
		// how much shorter the tail rings while the input plays (0 .. 0.9 of the 1 kHz decay), and how long until it rings in full again
		void setShorten(double _amount, double _releaseSec) { m_shortenTarget = _amount; m_releaseSec = _releaseSec; }
		void reset();
		// wet only, stereo in (summed to mono), stereo out
		void process(const float* _inL, const float* _inR, float* _outL, float* _outR, size_t _n);

		double rate() const { return m_rate; }

	private:
		void settle();	// the controls where they would have got to, at once: for when nothing plays
		void processChunk(const float* _inL, const float* _inR, float* _outL, float* _outR, size_t _n);
		void follow(const float* _inL, const float* _inR, size_t _n);
		float inputTarget() const { return m_design && m_design->fdn.hold ? 0.0f : 1.0f; }

		double m_rate = 48000;
		const Design* m_design = nullptr;
		Fdn m_fdn;
		Convolver m_conv;
		PreDelay m_pre;
		float m_earlyGain = 1, m_lateTarget = 1, m_late = 1;
		float m_input = 1;	// 0 when frozen
		Follower m_follower;
		double m_shorten = 0, m_shortenTarget = 0, m_releaseSec = 0.3;
		size_t m_quiet = 0, m_sleepAfter = 0;	// samples without a sound, in or out, and how many until nothing is left inside
		std::vector<float> m_mono, m_fl, m_fr;
	};

	// offline: the impulse response of a design, length in samples
	wav::Audio renderImpulse(const Design& _d, double _predelaySec, size_t _length, float _early = 1, float _late = 1);
}
