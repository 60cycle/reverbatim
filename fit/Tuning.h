#pragma once
// The constants of the fitter, as a table: Tuning.inc has the values, and reverbatim-tune tries others
namespace reverbatim
{
	struct Tuning
	{
#define TUNE(_name, _value, _min, _max, _what) double _name = _value;
#include "Tuning.inc"
#undef TUNE
	};

	struct TuningField
	{
		const char* name;
		double Tuning::* value;
		double min, max;
		const char* what;
	};

	inline constexpr TuningField kTuningFields[] = {
#define TUNE(_name, _value, _min, _max, _what) { #_name, &Tuning::_name, _min, _max, _what },
#include "Tuning.inc"
#undef TUNE
	};
}
