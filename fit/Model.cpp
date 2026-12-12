#include "Model.h"

#include <cmath>

namespace reverbatim
{
	namespace
	{
		std::string formatTag() { return "reverbatim-" + std::to_string(kFitFormat); }
	}

	json::Value toJson(const Fit& _f)
	{
		using json::Value;
		Value v = Value::object();
		v["format"] = Value::string(formatTag());
		v["name"] = Value::string(_f.name);
		if (!_f.factory.empty()) v["factory"] = Value::string(_f.factory);
		if (!_f.irHash.empty()) v["irHash"] = Value::string(_f.irHash);
		if (_f.fitter > 0) v["fitter"] = Value::number(_f.fitter);
		v["rate"] = Value::number(_f.rate);
		v["onsetSec"] = Value::number(_f.onsetSec);
		v["teSec"] = Value::number(_f.teSec);
		v["fadeSec"] = Value::number(_f.fadeSec);
		if (!_f.bridge.empty()) v["bridge"] = Value::numbers(_f.bridge);
		v["earlyL"] = Value::string(json::base64Floats(_f.early[0]));
		v["earlyR"] = Value::string(json::base64Floats(_f.early[1]));
		Value fdn = Value::object();
		fdn["delaySec"] = Value::numbers(_f.fdn.delaySec);
		fdn["t60"] = Value::numbers(_f.fdn.t60);
		fdn["toneDbL"] = Value::numbers(_f.fdn.toneDb[0]);
		fdn["toneDbR"] = Value::numbers(_f.fdn.toneDb[1]);
		fdn["theta"] = Value::number(_f.fdn.theta);
		if (!_f.fdn.correlation.empty()) fdn["correlation"] = Value::numbers(_f.fdn.correlation);
		v["fdn"] = fdn;
		v["targetT60"] = Value::numbers(_f.targetT60);
		v["modelT60"] = Value::numbers(_f.modelT60);
		Value valid = Value::array();
		for (bool b : _f.valid) valid.arr.push_back(Value::boolean(b));
		v["valid"] = valid;
		v["targetCorrelation"] = Value::number(_f.targetCorrelation);
		v["iterations"] = Value::number(_f.iterations);
		if (_f.match.cells > 0)
		{
			Value m = Value::object();
			m["tone"] = Value::number(_f.match.tone);
			m["handOver"] = Value::number(_f.match.handOver);
			m["stereo"] = Value::number(_f.match.stereo);
			m["density"] = Value::number(_f.match.density);
			m["ringing"] = Value::number(_f.match.ringing);
			m["toneDb"] = Value::number(_f.match.toneDb);
			m["cells"] = Value::number(_f.match.cells);
			v["match"] = m;
		}
		return v;
	}

	bool fromJson(const json::Value& _v, Fit& _f)
	{
		if (_v.getString("format") != formatTag()) return false;
		auto bands = [](const std::vector<double>& _src, BandArray& _dst)
		{
			if (_src.size() != kBands) return false;
			for (int k = 0; k < kBands; ++k) _dst[k] = _src[k];
			return true;
		};
		Fit f;
		f.name = _v.getString("name");
		f.factory = _v.getString("factory");
		f.irHash = _v.getString("irHash");
		f.fitter = static_cast<int>(_v.getNumber("fitter", 0));
		f.rate = _v.getNumber("rate", 0);
		f.onsetSec = _v.getNumber("onsetSec", 0);
		f.teSec = _v.getNumber("teSec", 0);
		f.fadeSec = _v.getNumber("fadeSec", 0);
		f.bridge = _v.getNumbers("bridge");
		f.early[0] = json::floatsFromBase64(_v.getString("earlyL"));
		f.early[1] = json::floatsFromBase64(_v.getString("earlyR"));
		const json::Value* fdn = _v.find("fdn");
		if (!fdn || f.rate <= 0 || f.early[0].empty() || f.early[0].size() != f.early[1].size()) return false;
		f.fdn.delaySec = fdn->getNumbers("delaySec");
		if (f.fdn.delaySec.empty()) return false;
		f.fdn.toneDb = { fdn->getNumbers("toneDbL"), fdn->getNumbers("toneDbR") };
		const size_t tones = f.fdn.toneDb[0].size();
		if (!bands(fdn->getNumbers("t60"), f.fdn.t60) || (tones != kBands && tones != kToneBands) || f.fdn.toneDb[1].size() != tones)
			return false;
		f.fdn.theta = fdn->getNumber("theta", M_PI / 4);
		f.fdn.correlation = fdn->getNumbers("correlation");
		if (!f.fdn.correlation.empty() && f.fdn.correlation.size() != kBands) return false;
		bands(_v.getNumbers("targetT60"), f.targetT60);
		bands(_v.getNumbers("modelT60"), f.modelT60);
		if (const json::Value* valid = _v.find("valid"); valid && valid->arr.size() == kBands)
			for (int k = 0; k < kBands; ++k) f.valid[k] = valid->arr[k].b;
		f.targetCorrelation = _v.getNumber("targetCorrelation", 1);
		f.iterations = static_cast<int>(_v.getNumber("iterations", 0));
		if (const json::Value* m = _v.find("match"))
		{
			f.match.tone = m->getNumber("tone", 0);
			f.match.handOver = m->getNumber("handOver", 0);
			f.match.stereo = m->getNumber("stereo", 0);
			f.match.density = m->getNumber("density", 0);
			f.match.ringing = m->getNumber("ringing", 0);
			f.match.toneDb = m->getNumber("toneDb", 0);
			f.match.cells = static_cast<int>(m->getNumber("cells", 0));
		}
		_f = std::move(f);
		return true;
	}
}
