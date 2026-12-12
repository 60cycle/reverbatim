#pragma once
// The parameters: what hosts and projects know each one by, which group it is in, and how it is shown and typed.
#include <juce_audio_processors/juce_audio_processors.h>

struct ReverbatimParams
{
	// new ones go at the end: hosts may keep automation by position
	enum Param
	{
		Mix, Predelay, Size, Decay, Damping, Early, Late, ModDepth, ModRate, Freeze,
		LowDecay, LowCut, HighCut, Width, Duck, DuckRelease,
		DecayOn, SpaceOn, BalanceOn, ToneOn, MotionOn, DuckOn,
		Shimmer, DuckShorten, NumParams
	};

	struct Info
	{
		const char* id;		// in projects and for the host: never another
		const char* name;
		Param group;		// the switch of the group it is in; NumParams: in none
		int version;		// the release it came with: Audio Unit hosts order them by it
	};
	// one line per Param, in its order
	static constexpr Info ParamInfo[NumParams] = {
		{ "mix", "Mix", NumParams, 1 },
		{ "predelay", "Pre-delay", SpaceOn, 1 },
		{ "size", "Size", SpaceOn, 1 },
		{ "decay", "Decay", DecayOn, 1 },
		{ "damping", "Damping", DecayOn, 1 },
		{ "early", "Early", BalanceOn, 1 },
		{ "late", "Late", BalanceOn, 1 },
		{ "modDepth", "Mod depth", MotionOn, 1 },
		{ "modRate", "Mod rate", MotionOn, 1 },
		{ "freeze", "Freeze", NumParams, 1 },
		{ "lowDecay", "Low decay", DecayOn, 2 },
		{ "lowCut", "Low cut", ToneOn, 2 },
		{ "highCut", "High cut", ToneOn, 2 },
		{ "width", "Width", ToneOn, 2 },
		{ "duck", "Duck amount", DuckOn, 2 },
		{ "duckRelease", "Duck release", DuckOn, 2 },
		{ "decayOn", "Decay on", NumParams, 2 },
		{ "spaceOn", "Space on", NumParams, 2 },
		{ "balanceOn", "Balance on", NumParams, 2 },
		{ "toneOn", "Tone & width on", NumParams, 2 },
		{ "motionOn", "Motion on", NumParams, 2 },
		{ "duckOn", "Ducking on", NumParams, 2 },
		{ "shimmer", "Shimmer", MotionOn, 3 },
		{ "duckShorten", "Duck shorten", DuckOn, 3 } };

	// every parameter with its range, its default and its text, in the order of Param
	static juce::AudioProcessorValueTreeState::ParameterLayout layout();

	// where a control stands at "off": what is shown and what is played go by the same
	static bool lowCutIsOff(float _hz);
	static bool highCutIsOff(float _hz);
	static bool percentIsOff(float _v);
	static bool levelIsOff(float _db);
	static bool duckIsOff(float _db);
	static float dbToGain(float _db);	// nothing at "off"
};
