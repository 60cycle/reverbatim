#include "Parameters.h"

namespace
{
	juce::String fmt(float _v, int _decimals, const char* _unit)
	{
		// juce::String(v, 0) is every digit there is, not none
		return (_decimals > 0 ? juce::String(_v, _decimals) : juce::String(juce::roundToInt(_v))) + _unit;
	}

	// a frequency or a time, the way it is read: 250 Hz, 8.0 kHz; 300 ms, 1.50 s
	juce::String fmtHz(float _v) { return _v < 999.5f ? fmt(_v, 0, " Hz") : fmt(_v / 1000, 1, " kHz"); }
	juce::String fmtMs(float _v) { return _v < 999.5f ? fmt(_v, 0, " ms") : fmt(_v / 1000, 2, " s"); }

	constexpr float g_lowCutOff = 20.0f, g_highCutOff = 20000.0f, g_levelOff = -36.0f;

	// what someone types: with the unit or without, a comma for the point, "8k", "1.5 s", "off"
	float parse(const juce::String& _text, const juce::NormalisableRange<float>& _r, float _off, bool _ms)
	{
		const auto t = _text.trim().toLowerCase().replaceCharacter(',', '.');
		if (t.contains("off")) return _off;
		const float v = t.getFloatValue();
		const auto unit = t.trimCharactersAtStart("+-.0123456789 ");
		if (unit.startsWith("k") || (_ms && unit.startsWith("s"))) return v * 1000;
		// a bare 8 for a cut of 8 kHz, 1.5 for 1.5 s: too low as it stands, right a thousand times up
		if (unit.isEmpty() && v < _r.start && v * 1000 >= _r.start && v * 1000 <= _r.end) return v * 1000;
		return v;
	}
}

bool ReverbatimParams::lowCutIsOff(float _hz) { return _hz < 20.5f; }
bool ReverbatimParams::highCutIsOff(float _hz) { return _hz > 19900.0f; }
bool ReverbatimParams::percentIsOff(float _v) { return _v < 0.5f; }
bool ReverbatimParams::levelIsOff(float _db) { return _db <= -35.9f; }
bool ReverbatimParams::duckIsOff(float _db) { return _db < 0.05f; }
float ReverbatimParams::dbToGain(float _db) { return levelIsOff(_db) ? 0.0f : juce::Decibels::decibelsToGain(_db); }

juce::AudioProcessorValueTreeState::ParameterLayout ReverbatimParams::layout()
{
	using namespace juce;
	AudioProcessorValueTreeState::ParameterLayout l;
	int next = 0;	// they are added in the order of Param
	auto info = [&](Param _p) -> const Info&
	{
		jassert(_p == next);
		++next;
		return ParamInfo[_p];
	};
	// _off: the value "off" stands for, where there is one
	auto add = [&](Param _p, NormalisableRange<float> _r, float _def, std::function<String(float, int)> _text, float _off)
	{
		const Info& i = info(_p);
		const bool ms = _text(_r.start, 0).endsWith("ms") || _text(_r.end, 0).endsWith("ms");
		l.add(std::make_unique<AudioParameterFloat>(ParameterID{ i.id, i.version }, i.name, _r, _def,
			AudioParameterFloatAttributes().withStringFromValueFunction(std::move(_text))
				.withValueFromStringFunction([_r, _off, ms](const String& _t) { return parse(_t, _r, _off, ms); })));
	};
	auto addSwitch = [&](Param _p, bool _def)
	{
		const Info& i = info(_p);
		l.add(std::make_unique<AudioParameterBool>(ParameterID{ i.id, i.version }, i.name, _def));
	};
	auto centred = [](float _lo, float _hi, float _centre)
	{
		NormalisableRange<float> r(_lo, _hi);
		r.setSkewForCentre(_centre);
		return r;
	};
	auto times = [](float v, int) { return fmt(v, 2, "x"); };
	auto level = [](float v, int) { return levelIsOff(v) ? String("off") : fmt(v, 1, " dB"); };
	auto percentOrOff = [](float v, int) { return percentIsOff(v) ? String("off") : fmt(v, 0, " %"); };

	add(Mix, { 0.0f, 100.0f }, 35.0f, [](float v, int) { return fmt(v, 0, " %"); }, 0.0f);
	add(Predelay, centred(0.0f, 250.0f, 40.0f), 0.0f, [](float v, int) { return "+" + fmt(v, v < 10 ? 1 : 0, " ms"); }, 0.0f);
	add(Size, centred(0.5f, 2.0f, 1.0f), 1.0f, times, 1.0f);
	add(Decay, centred(0.25f, 4.0f, 1.0f), 1.0f, times, 1.0f);
	add(Damping, { -50.0f, 50.0f }, 0.0f, [](float v, int) { return fmt(v, 0, " %"); }, 0.0f);
	add(Early, { g_levelOff, 6.0f }, 0.0f, level, g_levelOff);
	add(Late, { g_levelOff, 6.0f }, 0.0f, level, g_levelOff);
	add(ModDepth, centred(0.0f, 2.0f, 0.4f), 0.0f, [](float v, int) { return v <= 0.001f ? String("off") : fmt(v, 2, " ms"); }, 0.0f);
	add(ModRate, centred(0.1f, 5.0f, 1.0f), 0.6f, [](float v, int) { return fmt(v, 2, " Hz"); }, 0.6f);
	addSwitch(Freeze, false);

	add(LowDecay, centred(0.5f, 2.0f, 1.0f), 1.0f, times, 1.0f);
	add(LowCut, centred(g_lowCutOff, 1000.0f, 150.0f), g_lowCutOff, [](float v, int) { return lowCutIsOff(v) ? String("off") : fmtHz(v); }, g_lowCutOff);
	add(HighCut, centred(1000.0f, g_highCutOff, 5000.0f), g_highCutOff, [](float v, int) { return highCutIsOff(v) ? String("off") : fmtHz(v); }, g_highCutOff);
	add(Width, { 0.0f, 200.0f }, 100.0f, [](float v, int) { return v < 0.5f ? String("mono") : fmt(v, 0, " %"); }, 100.0f);
	add(Duck, { 0.0f, 24.0f }, 0.0f, [](float v, int) { return duckIsOff(v) ? String("off") : fmt(v, 1, " dB"); }, 0.0f);
	add(DuckRelease, centred(50.0f, 2000.0f, 400.0f), 300.0f, [](float v, int) { return fmtMs(v); }, 300.0f);
	for (Param group : { DecayOn, SpaceOn, BalanceOn, ToneOn, MotionOn, DuckOn }) addSwitch(group, true);

	add(Shimmer, { 0.0f, 100.0f }, 0.0f, percentOrOff, 0.0f);
	add(DuckShorten, { 0.0f, 90.0f }, 0.0f, percentOrOff, 0.0f);
	jassert(next == NumParams);
	return l;
}
