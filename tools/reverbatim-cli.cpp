// reverbatim: fit a reverb to an impulse response from the command line, render it, compare it.
// Its commands and what each takes: usage(), below. check is fit, render and report in one
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "../dsp/Output.h"
#include "../dsp/Reverb.h"
#include "../fit/Fit.h"
#include "../fit/Report.h"
#include "Synth.h"

using namespace reverbatim;

namespace
{
	struct Args
	{
		std::vector<std::string> pos;
		std::map<std::string, std::string> opt;
		bool has(const std::string& _k) const { return opt.count(_k) != 0; }
		std::string get(const std::string& _k, const std::string& _d = {}) const { auto it = opt.find(_k); return it == opt.end() ? _d : it->second; }
		double num(const std::string& _k, double _d) const
		{
			auto it = opt.find(_k);
			if (it == opt.end()) return _d;
			std::istringstream in(it->second);
			in.imbue(std::locale::classic());
			double v = _d;
			in >> v;
			return v;
		}
	};

	// the options that are there or not. Every other one, and -o, takes the word after it
	const char* const kSwitches[] = { "--strict", "--freeze", "--noisy", "--detail" };

	Args parseArgs(int _argc, char** _argv)
	{
		Args a;
		for (int i = 2; i < _argc; ++i)
		{
			std::string s = _argv[i];
			if (std::find(std::begin(kSwitches), std::end(kSwitches), s) != std::end(kSwitches)) a.opt[s] = "1";
			else if ((s.rfind("--", 0) == 0 || s == "-o") && i + 1 < _argc) a.opt[s] = _argv[++i];
			else a.pos.push_back(s);
		}
		return a;
	}

	int usage()
	{
		std::cerr << "usage:\n"
					 "  reverbatim fit <ir.wav> [-o fit.json] [--detail]\n"
					 "  reverbatim render <fit.json> -o <out.wav> [--rate R] [--seconds S] [controls]\n"
					 "  reverbatim report <target.wav> <model.wav> [--noisy]\n"
					 "  reverbatim check <ir.wav> [-o model.wav] [--strict]\n"
					 "  reverbatim process <fit.json> <in.wav> -o <out.wav> [--mix M] [controls]\n"
					 "  reverbatim synth <noise|network> -o <out.wav> [--seed N] [--rate R]\n"
					 "controls: --size --decay --low-decay --damping --mod-depth ms --mod-rate Hz --shimmer 0..1 --early --late --predelay ms --freeze\n"
					 "          --low-cut Hz --high-cut Hz --width 0..2, and for process --duck dB --duck-shorten 0..0.9 --duck-release ms\n"
					 "fit --detail: what the match is made of, and the decay per octave\n"
					 "report --noisy: the model is a recording too, with a noise floor of its own to be found\n";
		return 2;
	}

	bool loadWav(const std::string& _p, wav::Audio& _a)
	{
		std::string err;
		if (wav::read(_p, _a, &err)) return true;
		std::cerr << _p << ": " << err << "\n";
		return false;
	}

	bool loadFit(const std::string& _p, Fit& _f)
	{
		std::ifstream in(_p);
		std::stringstream ss;
		ss << in.rdbuf();
		json::Value v;
		if (!in || !json::parse(ss.str(), v) || !fromJson(v, _f)) { std::cerr << _p << ": not a fit file\n"; return false; }
		return true;
	}

	Controls controlsFrom(const Args& _a)
	{
		Controls c;
		c.size = _a.num("--size", 1);
		c.decay = _a.num("--decay", 1);
		c.lowDecay = _a.num("--low-decay", 1);
		c.damping = _a.num("--damping", 0);
		c.modDepthMs = _a.num("--mod-depth", 0);
		c.modRateHz = _a.num("--mod-rate", 0.6);
		c.shimmer = std::clamp(_a.num("--shimmer", 0), 0.0, 1.0);
		c.freeze = _a.has("--freeze");
		return c;
	}

	OutputControls outputFrom(const Args& _a)
	{
		OutputControls c;
		c.lowCutHz = _a.num("--low-cut", 0);
		c.highCutHz = _a.num("--high-cut", 0);
		c.width = _a.num("--width", 1);
		c.duckDb = _a.num("--duck", 0);
		c.duckReleaseSec = _a.num("--duck-release", 300) / 1000;
		return c;
	}

	void applyOutput(const OutputControls& _c, double _rate, const std::vector<float>& _dryL, const std::vector<float>& _dryR, std::vector<float>& _l, std::vector<float>& _r)
	{
		OutputStage o;
		o.set(_c);
		o.prepare(_rate);
		o.process(_dryL.data(), _dryR.data(), _l.data(), _r.data(), _l.size());
	}

	// the decay per octave, IR and fit, as the fitter measured them
	void printDecay(const Fit& _f)
	{
		std::printf("  octave   ");
		for (int k = 0; k < kBands; ++k) std::printf("%7s", bandHz(k) >= 1000 ? (std::to_string(static_cast<int>(bandHz(k) / 1000)) + "k").c_str() : std::to_string(static_cast<int>(bandHz(k))).c_str());
		std::printf("\n  IR    s  ");
		for (int k = 0; k < kBands; ++k) std::printf("%7.2f", _f.targetT60[k]);
		std::printf("\n  fit   s  ");
		for (int k = 0; k < kBands; ++k) std::printf("%7.2f", _f.modelT60[k]);
		std::printf("\n  error %%  ");
		for (int k = 0; k < kBands; ++k)
			if (_f.valid[k] && _f.targetT60[k] > 0) std::printf("%7.1f", std::round(1000 * (_f.modelT60[k] / _f.targetT60[k] - 1)) / 10 + 0.0);
			else std::printf("%7s", "-");
		std::printf("\n");
	}

	bool doFit(const wav::Audio& _ir, const std::string& _name, Fit& _f)
	{
		const auto t0 = std::chrono::steady_clock::now();
		std::string err;
		FitOptions o;
		if (!fitImpulseResponse(_ir, _f, err, o)) { std::cerr << _name << ": " << err << "\n"; return false; }
		_f.name = _name;
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		std::printf("fitted %s in %.0f ms, %d passes, te %.0f ms, pre-delay %.1f ms\n", _name.c_str(), ms, _f.iterations, _f.teSec * 1000, _f.onsetSec * 1000);
		return true;
	}

	wav::Audio renderFit(const Fit& _f, const Controls& _c, double _rate, double _seconds, float _early, float _late, double _predelaySec)
	{
		auto d = buildDesign(_f, _c, _rate);
		const double secs = _seconds > 0 ? _seconds : _f.onsetSec + _f.teSec + longestT60(_f.fdn, _c) * 1.2 + 0.1;
		return renderImpulse(*d, _predelaySec, static_cast<size_t>(secs * _rate), _early, _late);
	}
}

int main(int _argc, char** _argv)
{
	if (_argc < 2) return usage();
	const std::string cmd = _argv[1];
	const Args a = parseArgs(_argc, _argv);

	if (cmd == "fit" && a.pos.size() == 1)
	{
		wav::Audio ir;
		Fit f;
		if (!loadWav(a.pos[0], ir) || !doFit(ir, a.pos[0], f)) return 1;
		std::fputs(matchText(f.match, a.has("--detail")).c_str(), stdout);
		if (a.has("--detail")) printDecay(f);
		const std::string out = a.get("-o", "fit.json");
		std::ofstream(out) << json::stringify(toJson(f));
		std::printf("wrote %s\n", out.c_str());
		return 0;
	}
	if (cmd == "render" && a.pos.size() == 1 && a.has("-o"))
	{
		Fit f;
		if (!loadFit(a.pos[0], f)) return 1;
		const Controls c = controlsFrom(a);
		const double pre = a.has("--predelay") ? a.num("--predelay", 0) / 1000 : f.onsetSec;
		auto out = renderFit(f, c, a.num("--rate", f.rate), a.num("--seconds", 0), static_cast<float>(a.num("--early", 1)), static_cast<float>(a.num("--late", 1)), pre);
		OutputControls oc = outputFrom(a);
		oc.duckDb = 0;	// an impulse response has no dry signal to duck under
		const std::vector<float> silence(out.frames(), 0.0f);
		applyOutput(oc, out.rate, silence, silence, out.channels[0], out.channels[1]);
		return wav::write(a.get("-o"), out) ? 0 : 1;
	}
	if (cmd == "report" && a.pos.size() == 2)
	{
		wav::Audio t, m;
		if (!loadWav(a.pos[0], t) || !loadWav(a.pos[1], m)) return 1;
		std::cout << compare(t, m, !a.has("--noisy")).text();
		return 0;
	}
	if (cmd == "check" && a.pos.size() == 1)
	{
		wav::Audio ir;
		Fit f;
		if (!loadWav(a.pos[0], ir) || !doFit(ir, a.pos[0], f)) return 1;
		const auto model = renderFit(f, Controls{}, ir.rate, static_cast<double>(ir.frames()) / ir.rate, 1, 1, f.onsetSec);
		if (a.has("-o")) wav::write(a.get("-o"), model);
		const Report r = compare(ir, model, true, f.teSec);
		std::cout << r.text();
		if (a.has("--strict") && !r.passes(5, 1)) { std::cout << "FAIL\n"; return 1; }
		return 0;
	}
	if (cmd == "process" && a.pos.size() == 2 && a.has("-o"))
	{
		Fit f;
		wav::Audio in;
		if (!loadFit(a.pos[0], f) || !loadWav(a.pos[1], in)) return 1;
		const Controls c = controlsFrom(a);
		auto d = buildDesign(f, c, in.rate);
		Reverb r;
		r.prepare(in.rate);
		r.setLevels(static_cast<float>(a.num("--early", 1)), static_cast<float>(a.num("--late", 1)));
		r.setDesign(d.get());
		r.setPredelay(a.has("--predelay") ? a.num("--predelay", 0) / 1000 : f.onsetSec);
		r.setShorten(std::clamp(a.num("--duck-shorten", 0), 0.0, 0.9), outputFrom(a).duckReleaseSec);
		r.reset();
		const double mix = a.num("--mix", 0.3);
		const size_t tail = static_cast<size_t>((longestT60(f.fdn, c) + f.onsetSec + 0.2) * in.rate);
		const size_t n = in.frames() + tail;
		std::vector<float> l(n, 0.0f), rr(n, 0.0f), ol(n), orr(n);
		const auto& L = in.channels[0];
		const auto& R = in.channels[std::min<size_t>(1, in.channels.size() - 1)];
		std::copy(L.begin(), L.end(), l.begin());
		std::copy(R.begin(), R.end(), rr.begin());
		const auto t0 = std::chrono::steady_clock::now();
		r.process(l.data(), rr.data(), ol.data(), orr.data(), n);
		applyOutput(outputFrom(a), in.rate, l, rr, ol, orr);
		const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		std::printf("%.2f s of audio in %.3f s: %.1f%% of one core\n", n / in.rate, sec, 100 * sec / (n / in.rate));
		wav::Audio out;
		out.rate = in.rate;
		out.channels = { std::vector<float>(n), std::vector<float>(n) };
		float dry, wet;
		mixGains(static_cast<float>(mix), dry, wet);	// as the plugin mixes
		wet *= static_cast<float>(wetGain(f, in.rate));
		for (size_t i = 0; i < n; ++i)
		{
			out.channels[0][i] = dry * l[i] + wet * ol[i];
			out.channels[1][i] = dry * rr[i] + wet * orr[i];
		}
		return wav::write(a.get("-o"), out) ? 0 : 1;
	}
	if (cmd == "synth" && a.pos.size() == 1 && a.has("-o"))
	{
		wav::Audio ir;
		if (a.pos[0] == "noise")
		{
			synth::NoiseSpec s;
			s.rate = a.num("--rate", 48000);
			s.seed = static_cast<uint32_t>(a.num("--seed", 1));
			ir = synth::bandNoise(s);
		}
		else if (a.pos[0] == "network") ir = synth::refNetwork(a.num("--rate", 48000), 3.0, static_cast<uint32_t>(a.num("--seed", 7)));
		else return usage();
		return wav::write(a.get("-o"), ir) ? 0 : 1;
	}
	return usage();
}
