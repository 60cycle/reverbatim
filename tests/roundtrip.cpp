// The fit, checked by numbers: synthetic IRs whose decay is known, fitted and measured again.
#include <algorithm>
#include <array>
#include <clocale>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <locale>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Check.h"
#include "../core/Fft.h"
#include "../core/Math.h"
#include "../dsp/Output.h"
#include "../dsp/Reverb.h"
#include "../fit/Fit.h"
#include "../fit/Report.h"
#include "../tools/Synth.h"

using namespace reverbatim;

namespace
{
	// the hall most checks play: fitted once. Without a fit the check fails under the name given, and there is none
	const Fit* hallFit(const char* _who)
	{
		static Fit f;
		static std::string err;
		static const bool ok = fitImpulseResponse(synth::bandNoise(synth::NoiseSpec{}), f, err);
		if (!ok) check(false, (std::string(_who) + ": fit").c_str());
		return ok ? &f : nullptr;
	}

	// from silence, on a design
	void start(Reverb& _rev, const Design& _d, double _rate)
	{
		_rev.prepare(_rate);
		_rev.setDesign(&_d);
		_rev.reset();
	}

	wav::Audio stereo(double _rate, size_t _frames)
	{
		wav::Audio a;
		a.rate = _rate;
		a.channels.assign(2, std::vector<float>(_frames));
		return a;
	}

	// numbers written with a comma, as on a German computer, for as long as this lives
	struct CommaLocale
	{
		std::string saved;
		bool comma = false;	// there is such a locale on this computer

		CommaLocale()
		{
			const char* prev = std::setlocale(LC_ALL, nullptr);
			saved = prev ? prev : "C";
			comma = std::setlocale(LC_ALL, "de_DE.UTF-8") || std::setlocale(LC_ALL, "de_DE.utf8");
			try { std::locale::global(std::locale("de_DE.UTF-8")); } catch (...) {}
		}
		~CommaLocale()
		{
			std::locale::global(std::locale::classic());
			std::setlocale(LC_ALL, saved.c_str());
		}
	};

	wav::Audio render(const Fit& _f, const Controls& _c, double _rate, double _seconds)
	{
		auto d = buildDesign(_f, _c, _rate);
		return renderImpulse(*d, _f.onsetSec, static_cast<size_t>(_seconds * _rate));
	}

	// the power of the octave around a frequency, in dB, over a piece of both channels
	double octaveDb(const wav::Audio& _a, double _hz, double _fromSec, double _toSec)
	{
		const size_t from = static_cast<size_t>(_fromSec * _a.rate), len = static_cast<size_t>((_toSec - _fromSec) * _a.rate), n = nextPow2(len);
		Fft<double> fft(n);
		double e = 0;
		for (const auto& ch : _a.channels)
		{
			std::vector<std::complex<double>> x(n);
			for (size_t i = 0; i < len; ++i) x[i] = ch[from + i] * (0.5 - 0.5 * std::cos(2 * M_PI * static_cast<double>(i) / static_cast<double>(len)));
			fft.transform(x.data(), false);
			const double bin = _a.rate / static_cast<double>(n);
			for (size_t k = static_cast<size_t>(_hz * M_SQRT1_2 / bin); k < static_cast<size_t>(_hz * M_SQRT2 / bin); ++k) e += std::norm(x[k]);
		}
		return 10 * std::log10(e / static_cast<double>(len) + 1e-30);
	}

	double energyDb(const wav::Audio& _a, double _fromSec, double _toSec)
	{
		double e = 0;
		for (const auto& ch : _a.channels)
			for (size_t i = static_cast<size_t>(_fromSec * _a.rate); i < static_cast<size_t>(_toSec * _a.rate); ++i) e += static_cast<double>(ch[i]) * ch[i];
		return 10 * std::log10(e + 1e-30);
	}

	// the analysis alone against a decay that is the same in every band
	void analyserFlat()
	{
		synth::NoiseSpec s;
		s.t60 = [](double) { return 1.5; };
		const Analysis a = analyse(synth::bandNoise(s));
		double worst = 0;
		for (int k = 1; k < kBands; ++k)
			if (a.valid(k)) worst = std::max(worst, std::abs(a.t60(k) / 1.5 - 1));
		check(worst < 0.03, "analysis: flat 1.5 s decay measured within 3% in every band from 63 Hz", worst * 100);
	}

	void analyserHall()
	{
		synth::NoiseSpec s;
		const Analysis a = analyse(synth::bandNoise(s));
		double worst = 0;
		int valid = 0;
		for (int k = 1; k < kBands - 1; ++k)
			if (a.valid(k)) { ++valid; worst = std::max(worst, std::abs(a.t60(k) / s.t60(bandHz(k)) - 1)); }
		check(valid >= 7, "analysis: hall bands 63 Hz .. 8 kHz measurable", valid);
		check(worst < 0.10, "analysis: hall decay per octave within 10% of the third-octave truth", worst * 100);
	}

	// what is trusted is measured right, also close to the noise: against the same IR without any
	void analyserNoise()
	{
		double worst = 0;
		int valid = 0;
		for (uint32_t seed = 1; seed <= 6; ++seed)
			for (const double floorDb : { -80.0, -70.0 })
			{
				const Analysis a = analyse(synth::refNetwork(48000, 3.0, seed, floorDb));
				const Analysis clean = analyse(synth::refNetwork(48000, 3.0, seed, -250), AnalysisOptions{ a.teSec });
				for (int k = 0; k < kBands; ++k)
					if (a.valid(k)) { ++valid; worst = std::max(worst, std::abs(std::log2(a.t60(k) / clean.t60(k)))); }
			}
		check(valid >= 90, "analysis: in noise, most bands still measurable (of 120)", valid);
		check(worst < 0.5, "analysis: and none of them far off (octaves)", worst);
	}

	// IRs of many kinds: the fit comes close in every band up to _bands, and no band runs away and takes others with it
	void closeFit(const std::string& _name, const wav::Audio& _ir, int _bands = kBands)
	{
		Fit f;
		std::string err;
		if (!fitImpulseResponse(_ir, f, err)) { check(false, (_name + ": " + err).c_str()); return; }
		const Report r = compare(_ir, render(f, Controls{}, _ir.rate, static_cast<double>(_ir.frames()) / _ir.rate), true, f.teSec);
		double t60 = 0, excess = 0;
		for (int k = 0; k < _bands; ++k)
		{
			const BandReport& b = r.bands[k];
			if (!b.valid) continue;
			if (k >= 2) t60 = std::max(t60, std::abs(b.t60ErrorPct));	// below, a short decay holds too few modes to say
			excess = std::max(excess, b.edcErrorDb - b.edcToleranceDb(3.0));
		}
		check(t60 < 10, (_name + ": T60 within 10%").c_str(), t60);
		check(excess <= 0, (_name + ": decay curves within 3 dB, or what two takes differ by").c_str(), excess);
	}

	void manyKinds()
	{
		for (uint32_t seed = 1; seed <= 8; ++seed) closeFit("network " + std::to_string(seed), synth::refNetwork(48000, 3.0, seed));
		closeFit("network 1 at 44.1 kHz", synth::refNetwork(44100, 3.0, 1));
		synth::NoiseSpec s;
		s.seconds = 3;
		for (s.seed = 1; s.seed <= 2; ++s.seed)
		{
			const std::string n = " " + std::to_string(s.seed);
			s.t60 = [](double _hz) { return 2.0 / (1 + std::pow(_hz / 3000, 1.5)); };
			closeFit("the highs lost to the air" + n, synth::bandNoise(s));
			s.t60 = [](double _hz) { return 1.8 / (1 + std::pow(150 / _hz, 1.5)); };
			closeFit("hardly any lows" + n, synth::bandNoise(s));
			// steeper than a filter of octaves can be: the top band cannot follow, the others must not suffer for it
			s.t60 = [](double _hz) { return _hz < 500 ? 2.0 : _hz < 2000 ? 1.2 : _hz < 6000 ? 0.5 : 0.15; };
			closeFit("decays in steps, up to 8 kHz" + n, synth::bandNoise(s), kBands - 1);
		}
	}

	// The yardstick the fitter is tuned by (fit/Match.h): 1 for another take of the same hall, and each way to be wrong found by the
	// number that is there for it. Were it blind to one, tuning would not just miss that but make it worse
	void yardstick()
	{
		auto take = [](uint32_t _seed, double _longer = 1)
		{
			synth::NoiseSpec s;
			s.seed = _seed;
			const auto t60 = s.t60;
			s.t60 = [t60, _longer](double _hz) { return _longer * t60(_hz); };
			return synth::bandNoise(s);
		};
		constexpr double from = 0.1;
		const wav::Audio ir = take(1);
		const Reference reference(ir, from);
		double sum = 0, worst = 0;
		for (uint32_t seed = 2; seed <= 7; ++seed)
		{
			const double m = reference.compare(take(seed), false).match.total();
			sum += m / 6;
			worst = std::max(worst, m);
		}
		check(std::abs(sum - 1) < 0.15 && worst < 1.3, "match: 1 for a second take of the same hall (mean of six)", sum);
		check(reference.compare(ir, false).match.total() < 0.05, "match: 0 for the IR itself", reference.compare(ir, false).match.total());

		const wav::Audio other = take(2);
		const Match same = reference.compare(other, false).match;
		const Match longer = reference.compare(take(2, 1.15), false).match;
		check(longer.tone > 1.5 * same.tone, "match: a decay 15% longer is heard in the tone (against a second take)", longer.tone / same.tone);

		wav::Audio changed = other;
		for (size_t i = 0; i < changed.frames(); ++i) changed.channels[0][i] = changed.channels[1][i] = static_cast<float>(M_SQRT1_2) * (other.channels[0][i] + other.channels[1][i]);
		const Match mono = reference.compare(changed, false).match;
		check(mono.stereo > 5 * same.stereo, "match: mono is heard in the stereo", mono.stereo / same.stereo);

		// as wide as it was all in all, but the bass wide and the treble narrow: one number for the whole band does not see it
		changed = other;
		double lowM = 0, lowS = 0;
		for (size_t i = 0; i < changed.frames(); ++i)
		{
			const double m = 0.5 * (other.channels[0][i] + other.channels[1][i]), s = 0.5 * (other.channels[0][i] - other.channels[1][i]);
			lowM += 0.1 * (m - lowM);	// one pole at 0.8 kHz
			lowS += 0.1 * (s - lowS);
			const double mid = 0.5 * lowM + 1.2 * (m - lowM), side = 1.4 * lowS + 0.8 * (s - lowS);
			changed.channels[0][i] = static_cast<float>(mid + side);
			changed.channels[1][i] = static_cast<float>(mid - side);
		}
		const Match tilted = reference.compare(changed, false).match;
		check(tilted.stereo > 3 * same.stereo, "match: so is a width that is right on the whole and wrong in every octave", tilted.stereo / same.stereo);

		changed = other;
		const size_t dip = static_cast<size_t>((0.005 + from) * ir.rate), dipEnd = dip + static_cast<size_t>(0.08 * ir.rate);
		for (auto& c : changed.channels)
			for (size_t i = dip; i < dipEnd; ++i) c[i] *= 0.6f;
		const Match dipped = reference.compare(changed, false).match;
		check(dipped.handOver > 2 * same.handOver, "match: a dip of 4 dB after the hand-over is heard there", dipped.handOver / same.handOver);

		// every second millisecond silent, at the same level
		changed = other;
		for (auto& c : changed.channels)
			for (size_t i = dip; i < c.size(); ++i) c[i] *= i / 48 % 2 ? static_cast<float>(M_SQRT2) : 0.0f;
		const Match sparse = reference.compare(changed, false).match;
		check(sparse.density > 2 * same.density, "match: a tail full of holes is heard in the density", sparse.density / same.density);

		const Match rings = reference.compare(synth::refNetwork(48000, 3.5), false).match;
		check(rings.ringing > 5 && same.ringing < 1, "match: a network with few modes is heard in the ringing", rings.ringing);
	}

	// the rooms Reverbatim comes with, which are recordings: a synthetic IR is as wide in the bass as above, and has no seats
	void realRooms()
	{
		double sum = 0;
		const char* const rooms[] = { "small_club", "theatre", "chamber_hall", "concert_hall", "church" };
		for (const std::string name : rooms)
		{
			wav::Audio ir;
			Fit f;
			std::string err;
			if (!wav::read(std::string(REVERBATIM_FACTORY) + "/" + name + ".wav", ir, &err) || !fitImpulseResponse(ir, f, err)) { check(false, (name + ": " + err).c_str()); continue; }
			const Match m = compare(ir, render(f, Controls{}, ir.rate, static_cast<double>(ir.frames()) / ir.rate), true, f.teSec).match;
			check(m.total() < 1.4 && m.stereo < 1, (name + ": as close as a second recording, or nearly (1; its stereo below that)").c_str(), m.total());
			check(f.match.cells > 0 && std::abs(f.match.total() - m.total()) < 0.01, (name + ": the fit carries the match it comes to, for the UI").c_str(), f.match.total());
			sum += m.total() / std::size(rooms);
		}
		check(sum < 1.1, "the real rooms: as close as a second recording, on the whole", sum);
	}

	// AIFF and AIFF-C, as a Mac or Logic writes them, written here byte by byte: the CLI and the tuner read them as the plugin does
	void aiff()
	{
		auto be = [](std::string& _s, uint64_t _v, int _bytes) { for (int i = _bytes - 1; i >= 0; --i) _s += static_cast<char>(_v >> (8 * i) & 0xFF); };
		// 3 frames, 2 channels: the samples as fractions of full scale, the same in every file
		const double want[3][2] = { { 0.5, -0.25 }, { -1, 0.125 }, { 0.75, 0 } };
		auto file = [&](const char* _form, int _bits, const char* _type, bool _little, bool _float)
		{
			std::string comm, data;
			be(comm, 2, 2); be(comm, 3, 4); be(comm, static_cast<uint64_t>(_bits), 2);
			be(comm, 0x400E, 2); be(comm, 0xAC44000000000000ull, 8);	// 44100 Hz, as an 80-bit float
			if (_type) { comm += _type; comm += '\0'; comm += '\0'; }	// the type and an empty name
			be(data, 0, 4); be(data, 0, 4);
			for (const auto& frame : want)
				for (double x : frame)
				{
					uint64_t v;
					if (_float) { const float f = static_cast<float>(x); uint32_t u; std::memcpy(&u, &f, 4); v = u; }
					else v = static_cast<uint64_t>(static_cast<int64_t>(std::max(-1.0, std::min(x, 1.0 - std::ldexp(1, 1 - _bits))) * std::ldexp(1, _bits - 1)));
					std::string bytes;
					be(bytes, v, _bits / 8);
					if (_little) std::reverse(bytes.begin(), bytes.end());
					data += bytes;
				}
			std::string body = _form;
			body += "NAME"; be(body, 3, 4); body += "ir"; body += '\0'; body += '\0';	// odd length, padded
			body += "COMM"; be(body, comm.size(), 4); body += comm;
			body += "SSND"; be(body, data.size(), 4); body += data;
			std::string out = "FORM";
			be(out, body.size(), 4);
			return out + body;
		};
		auto reads = [&](const std::string& _bytes, double _within)
		{
			const std::string path = std::string(REVERBATIM_TMP) + "/aiff-check.aif";
			{ std::ofstream(path, std::ios::binary) << _bytes; }
			wav::Audio a;
			const bool ok = wav::read(path, a);
			std::remove(path.c_str());
			if (!ok || a.rate != 44100 || a.channels.size() != 2 || a.frames() != 3) return false;
			for (size_t i = 0; i < 3; ++i)
				for (size_t c = 0; c < 2; ++c)
					if (std::abs(a.channels[c][i] - want[i][c]) > _within) return false;
			return true;
		};
		check(reads(file("AIFF", 16, nullptr, false, false), 1e-4), "AIFF: 16-bit read, past a chunk of odd length");
		check(reads(file("AIFF", 24, nullptr, false, false), 1e-6), "AIFF: 24-bit read");
		check(reads(file("AIFC", 16, "sowt", true, false), 1e-4), "AIFF-C: little-endian 16-bit read");
		check(reads(file("AIFC", 32, "fl32", false, true), 0), "AIFF-C: float read");
		check(!reads(file("AIFC", 16, "ima4", false, false), 1), "AIFF-C: compressed refused");
	}

	void roundTrip(const char* _name, const wav::Audio& _ir)
	{
		Fit f;
		std::string err;
		const bool ok = fitImpulseResponse(_ir, f, err);
		check(ok, (std::string(_name) + ": fit " + err).c_str(), f.iterations);
		if (!ok) return;
		const wav::Audio model = render(f, Controls{}, _ir.rate, static_cast<double>(_ir.frames()) / _ir.rate);
		const Report r = compare(_ir, model, true, f.teSec);	// from the hand-over: where the network takes over
		std::printf("%s", r.text().c_str());
		check(r.worstT60ErrorPct <= 5, (std::string(_name) + ": T60 within 5% in every measurable band").c_str(), r.worstT60ErrorPct);
		double edcExcess = 0;
		for (const auto& b : r.bands)
			if (b.valid) edcExcess = std::max(edcExcess, b.edcErrorDb - b.edcToleranceDb(1.0));
		check(edcExcess <= 0, (std::string(_name) + ": decay curves no further from the IR than a second take of it (or 1 dB) over the first 30 dB").c_str(), edcExcess);
		// as dense in frequency as the IR: a network with too few modes rings (2 and more), a room does not (1)
		check(r.modelTexture > 0 && r.modelTexture <= 1.25 * std::max(1.0, r.targetTexture), (std::string(_name) + ": tail no more ringing than the IR's (1 = noise)").c_str(), r.modelTexture);
		check(std::abs(r.modelCorrelation - r.targetCorrelation) < 0.15, (std::string(_name) + ": tail correlation within 0.15").c_str(), r.modelCorrelation - r.targetCorrelation);

		// before the fade the model is the IR itself
		const size_t start = static_cast<size_t>(f.onsetSec * _ir.rate + 0.5);
		const size_t until = static_cast<size_t>((f.teSec - f.fadeSec) * _ir.rate);
		double worst = 0, peak = 0;
		for (int c = 0; c < 2; ++c)
			for (size_t i = 0; i < until; ++i)
			{
				worst = std::max(worst, static_cast<double>(std::abs(model.channels[c][start + i] - _ir.channels[c][start + i])));
				peak = std::max(peak, static_cast<double>(std::abs(_ir.channels[c][start + i])));
			}
		check(worst < 1e-4 * peak, (std::string(_name) + ": early part plays the IR exactly").c_str(), worst / peak);

		// the Decay control does what it says
		Controls twice;
		twice.decay = 2;
		const wav::Audio slow = render(f, twice, _ir.rate, f.onsetSec + f.teSec + longestT60(f.fdn, twice) * 1.1);
		const Analysis a1 = analyse(model, AnalysisOptions{ f.teSec, true });
		const Analysis a2 = analyse(slow, AnalysisOptions{ f.teSec, true });
		double worstRatio = 0;
		// from 500 Hz: below, a band holds too few modes for one render to measure its decay to 5%
		for (int k = 4; k < kBands - 1; ++k)
			if (f.valid[k]) worstRatio = std::max(worstRatio, std::abs(a2.t60(k) / a1.t60(k) / 2 - 1));
		check(worstRatio < 0.05, (std::string(_name) + ": Decay x2 doubles T60 within 5%, 500 Hz .. 8 kHz").c_str(), worstRatio * 100);

		// another sample rate
		const wav::Audio at44 = render(f, Controls{}, 44100, static_cast<double>(_ir.frames()) / _ir.rate);
		const Analysis a44 = analyse(at44, AnalysisOptions{ f.teSec, true });
		double worst44 = 0;
		for (int k = 1; k < kBands - 1; ++k)
			if (f.valid[k]) worst44 = std::max(worst44, std::abs(a44.t60(k) / f.targetT60[k] - 1));
		check(worst44 < 0.06, (std::string(_name) + ": at 44.1 kHz T60 within 6%").c_str(), worst44 * 100);

		// a fit survives a trip through JSON, also with a comma locale
		Fit back;
		bool parsed = false, comma = false;
		{
			const CommaLocale locale;
			comma = locale.comma;
			const std::string js = json::stringify(toJson(f));
			json::Value v;
			parsed = json::parse(js, v) && fromJson(v, back);
		}
		check(parsed && back.irHash == f.irHash && back.fitter == f.fitter && back.fdn.t60 == f.fdn.t60 && back.fdn.delaySec == f.fdn.delaySec && back.fdn.correlation == f.fdn.correlation && back.bridge == f.bridge && back.early[1] == f.early[1]
			  && back.match.cells == f.match.cells && back.match.total() == f.match.total(),
			  comma ? "fit survives JSON under a comma locale" : "fit survives JSON (no comma locale installed)");
	}

	// Low decay scales the bass only, and no corner of the decay controls makes the network grow
	void decayControls()
	{
		const Fit* hall = hallFit("decay controls");
		if (!hall) return;
		const Fit& f = *hall;
		Controls c;
		c.lowDecay = 2;
		const BandArray plain = effectiveT60(f.fdn, Controls{}), low = effectiveT60(f.fdn, c);
		double worst = 0;
		const double want[kBands] = { 2, 2, 2, std::pow(2, 2 / 3.0), std::pow(2, 1 / 3.0), 1, 1, 1, 1, 1 };
		for (int k = 0; k < kBands; ++k) worst = std::max(worst, std::abs(low[k] / plain[k] / want[k] - 1));
		check(worst < 1e-9, "Low decay 2x: twice the decay up to 125 Hz, none of it from 1 kHz", worst);
		const Analysis a1 = analyse(render(f, Controls{}, 48000, 4), AnalysisOptions{ f.teSec, true });
		const Analysis a2 = analyse(render(f, c, 48000, 8), AnalysisOptions{ f.teSec, true });
		const double bass = a2.t60(2) / a1.t60(2), treble = a2.t60(6) / a1.t60(6);
		check(std::abs(bass / 2 - 1) < 0.15, "Low decay 2x as measured at 125 Hz (ratio)", bass);
		check(std::abs(treble - 1) < 0.05, "Low decay 2x leaves 2 kHz alone (ratio)", treble);

		for (double lowDecay : { 0.5, 2.0 })
			for (double damping : { -0.5, 0.5 })
				for (double shimmer : { 0.0, 0.5, 1.0 })
				{
					Controls x;
					x.decay = 4;
					x.lowDecay = lowDecay;
					x.damping = damping;
					x.shimmer = shimmer;
					const double t = longestT60(f.fdn, x);
					const wav::Audio h = render(f, x, 48000, t + 1);
					// the slowest band falls 30 dB in half its T60; allow it a fifth less
					const double fall = energyDb(h, 0.5, 1) - energyDb(h, 0.5 + t / 2, 1 + t / 2);
					char what[140];
					std::snprintf(what, sizeof what, "Decay 4x, Low decay %.1fx, Damping %.0f%%, Shimmer %.0f%%: the tail dies away (dB in half a T60)", lowDecay, damping * 100, shimmer * 100);
					check(fall > 24, what, fall);
				}
	}

	// the controls are for turning while it rings: a low tone, held, has nothing above 2 kHz unless something clicks
	void turning()
	{
		const Fit* hall = hallFit("turning");
		if (!hall) return;
		const Fit& f = *hall;
		const double sr = 48000;
		const size_t block = 240, n = static_cast<size_t>(4 * sr), from = static_cast<size_t>(2.5 * sr);
		struct Move { const char* name; void (*set)(Controls&, double); };
		const Move moves[] = {
			{ "Size", [](Controls& _c, double _t) { _c.size = std::pow(1.5, _t); } },
			{ "Depth", [](Controls& _c, double _t) { _c.modDepthMs = _t; } },
			{ "Rate", [](Controls& _c, double _t) { _c.modDepthMs = 0.5; _c.modRateHz = 0.6 + 2.4 * _t; } },
			{ "Decay", [](Controls& _c, double _t) { _c.decay = std::pow(0.4, _t); } },
			{ "Low decay", [](Controls& _c, double _t) { _c.lowDecay = std::pow(2, _t); } },
			{ "Damping", [](Controls& _c, double _t) { _c.damping = 0.4 * _t; } },
			{ "Pre-delay", [](Controls&, double) {} },
			{ "Size, moving", [](Controls& _c, double _t) { _c.modDepthMs = 0.5; _c.size = std::pow(0.6, _t); } } };
		for (const auto& m : moves)
			for (const size_t steps : { 20, 1 })	// as a knob is dragged, and as one is reset
			{
				std::vector<std::shared_ptr<Design>> d;
				for (size_t s = 0; s <= steps; ++s)
				{
					Controls c;
					m.set(c, static_cast<double>(s) / static_cast<double>(steps));
					d.push_back(buildDesign(f, c, sr));
				}
				const bool pre = std::strcmp(m.name, "Pre-delay") == 0;	// not part of a design
				Reverb rev;
				start(rev, *d[0], sr);
				std::vector<float> in(n), l(n), r(n);
				for (size_t i = 0; i < n; ++i) in[i] = static_cast<float>(0.25 * std::sin(2 * M_PI * 200 * static_cast<double>(i) / sr) * std::min(1.0, static_cast<double>(i) / (0.5 * sr)));
				for (size_t i = 0; i < n; i += block)
				{
					if (i >= from && (i - from) % 1200 == 0 && (i - from) / 1200 < steps)
					{
						const size_t s = (i - from) / 1200 + 1;
						rev.setDesign(d[s].get());
						if (pre) rev.setPredelay(0.0525 * static_cast<double>(s) / static_cast<double>(steps));
					}
					rev.process(&in[i], &in[i], &l[i], &r[i], block);
				}
				std::vector<float> high = l, other = l;
				OutputControls oc;
				oc.lowCutHz = 2000;
				for (int pass = 0; pass < 3; ++pass)	// 120 dB down at 200 Hz
				{
					OutputStage o;
					o.set(oc);
					o.prepare(sr);
					o.process(in.data(), in.data(), high.data(), other.data(), n);
				}
				double click = 0, peak = 0;
				for (size_t i = from; i < n; ++i)
				{
					click = std::max(click, static_cast<double>(std::abs(high[i])));
					peak = std::max(peak, static_cast<double>(std::abs(l[i])));
				}
				const double db = 20 * std::log10(click / peak);
				check(db < -38, (std::string(m.name) + (steps > 1 ? " dragged" : " set") + " while it rings: no clicks (dB against the tone)").c_str(), db);
			}
	}

	// Size back and forth without a pause, at the longest decay: the lines are read twice while they fade, and it must not add up
	void sweeping()
	{
		const Fit* hall = hallFit("sweeping");
		if (!hall) return;
		const Fit& f = *hall;
		const double sr = 48000;
		std::vector<std::shared_ptr<Design>> d;
		for (int i = 0; i < 12; ++i)
		{
			Controls c;
			c.decay = 4;
			c.lowDecay = 2;
			c.shimmer = 0.5;
			c.size = std::pow(2.0, std::sin(2 * M_PI * i / 12));
			d.push_back(buildDesign(f, c, sr));
		}
		Reverb rev;
		start(rev, *d[0], sr);
		const size_t block = 480, n = static_cast<size_t>(12 * sr);
		synth::Random rng(4);
		wav::Audio out = stereo(sr, n);
		std::vector<float> x(n, 0.0f);
		for (size_t i = 0; i < static_cast<size_t>(2 * sr); ++i) x[i] = static_cast<float>(0.1 * rng.normal());
		for (size_t i = 0, k = 0; i < n; i += block, ++k)
		{
			if (k % 4 == 0) rev.setDesign(d[k / 4 % d.size()].get());
			rev.process(&x[i], &x[i], &out.channels[0][i], &out.channels[1][i], block);
		}
		const double fall = energyDb(out, 2.5, 4.5) - energyDb(out, 9.5, 11.5);
		check(fall > 20, "Size swept without a pause, Decay 4x, Shimmer 50%: the tail dies away (dB in 7 s)", fall);
	}

	// Shimmer: a tone climbs by octaves as it rings, and the early part stays the IR's
	void shimmer()
	{
		const Fit* hall = hallFit("shimmer");
		if (!hall) return;
		const Fit& f = *hall;
		const double sr = 48000;
		const size_t n = static_cast<size_t>(2 * sr), burst = static_cast<size_t>(0.2 * sr);
		std::vector<float> in(n, 0.0f);
		for (size_t i = 0; i < burst; ++i)
			in[i] = static_cast<float>(std::sin(2 * M_PI * 500 * static_cast<double>(i) / sr) * (0.5 - 0.5 * std::cos(2 * M_PI * static_cast<double>(i) / static_cast<double>(burst))));
		auto play = [&](double _shimmer)
		{
			Controls c;
			c.shimmer = _shimmer;
			const auto d = buildDesign(f, c, sr);
			Reverb rev;
			start(rev, *d, sr);
			wav::Audio out = stereo(sr, n);
			rev.process(in.data(), in.data(), out.channels[0].data(), out.channels[1].data(), n);
			return out;
		};
		const wav::Audio plain = play(0), half = play(0.5), full = play(1);
		// how far the octaves above the tone are under it, sooner and later
		auto above = [](const wav::Audio& _a, double _hz, double _from) { return octaveDb(_a, _hz, _from, _from + 0.3) - octaveDb(_a, 500, _from, _from + 0.3); };
		check(above(plain, 1000, 0.5) < -50, "shimmer: without it the tone stays where it is (1 kHz against 500 Hz, dB)", above(plain, 1000, 0.5));
		check(above(half, 1000, 0.5) > -15 && above(full, 1000, 0.5) > above(half, 1000, 0.5) + 3, "shimmer: an octave up, and more of it with more (dB)", above(full, 1000, 0.5));
		const double climbed = std::min(above(half, 1000, 1.2) - above(half, 1000, 0.3), above(half, 2000, 1.2) - above(half, 2000, 0.3));
		check(climbed > 3, "shimmer: it climbs on as it rings (1 and 2 kHz against 500 Hz, 0.9 s later, dB)", climbed);

		Controls c;
		const double early = f.onsetSec + f.teSec - f.fadeSec;
		const double fitted = energyDb(render(f, c, sr, 1), 0, early);
		c.shimmer = 1;
		const double moved = energyDb(render(f, c, sr, 1), 0, early) - fitted;
		check(std::abs(moved) < 1, "shimmer: the early part as loud as the fit's (dB)", moved);
	}

	// Shorten: the decay itself is shorter while the input plays, and whole again after it.
	// Left against right, the input is heard by what follows it and sums to nothing for the reverb, which is mono in
	void shorten()
	{
		const Fit* hall = hallFit("shorten");
		if (!hall) return;
		const Fit& f = *hall;
		const double sr = 48000;
		const size_t n = static_cast<size_t>(4 * sr), lead = static_cast<size_t>(0.2 * sr);
		const auto d = buildDesign(f, Controls{}, sr);
		// a click after a fifth of a second, over an input that plays until _until
		auto play = [&](double _amount, double _until)
		{
			synth::Random rng(9);
			std::vector<float> l(lead + n, 0.0f), r(lead + n, 0.0f), ol(lead + n), orr(lead + n);
			for (size_t i = 0; i < lead + static_cast<size_t>(_until * sr); ++i) r[i] = -(l[i] = static_cast<float>(0.6 * rng.uniform() - 0.3));
			l[lead] = r[lead] = 1;
			Reverb rev;
			rev.prepare(sr);
			rev.setDesign(d.get());
			rev.setShorten(_amount, 0.1);
			rev.reset();
			for (size_t i = 0; i < lead + n; i += 100) rev.process(&l[i], &r[i], &ol[i], &orr[i], std::min<size_t>(100, lead + n - i));
			wav::Audio out;
			out.rate = sr;
			out.channels = { { ol.begin() + static_cast<long>(lead), ol.end() }, { orr.begin() + static_cast<long>(lead), orr.end() } };
			return out;
		};
		const wav::Audio plain = play(0, 4), shorter = play(0.75, 4), after = play(0.75, 0.3);
		const double t1 = analyse(plain, AnalysisOptions{ f.teSec, true }).t60(5), t2 = analyse(shorter, AnalysisOptions{ f.teSec, true }).t60(5);
		check(std::abs(t2 / t1 / 0.25 - 1) < 0.05, "Shorten 75%: a quarter of the decay at 1 kHz while the input plays (ratio)", t2 / t1);
		auto fall = [](const wav::Audio& _a) { return octaveDb(_a, 1000, 0.6, 0.9) - octaveDb(_a, 1000, 1.4, 1.7); };
		check(std::abs(fall(after) - fall(plain)) < 2, "Shorten: the fitted decay again after the input (dB off over 0.8 s)", fall(after) - fall(plain));
		check(octaveDb(after, 1000, 0.6, 0.9) - octaveDb(plain, 1000, 0.6, 0.9) < -8, "Shorten: and what went does not come back (dB)", octaveDb(after, 1000, 0.6, 0.9) - octaveDb(plain, 1000, 0.6, 0.9));
		const double early = f.teSec - f.fadeSec, moved = energyDb(play(0.9, 4), 0, early) - energyDb(plain, 0, early);
		check(std::abs(moved) < 1, "Shorten 90%: the early part as loud as the fit's (dB)", moved);
	}

	// Freeze pressed in a decaying tail, held, let go: the level stays where it was at each switch
	void freeze(double _shimmer)
	{
		std::printf("freeze, Shimmer %.0f%%:\n", _shimmer * 100);
		const Fit* hall = hallFit("freeze");
		if (!hall) return;
		const Fit& f = *hall;
		const double sr = 48000;
		const size_t block = 64;
		Controls c;
		c.shimmer = _shimmer;
		const auto open = buildDesign(f, c, sr);
		c.freeze = true;
		const auto frozen = buildDesign(f, c, sr);
		const size_t stop = static_cast<size_t>(1.5 * sr) / block * block, press = stop + static_cast<size_t>(0.5 * sr) / block * block;
		const size_t release = press + static_cast<size_t>(10 * sr) / block * block, end = release + static_cast<size_t>(0.5 * sr) / block * block;

		// power over several takes: one alone wanders by a dB or two
		std::vector<double> held(end), plain(end);
		for (unsigned take = 0; take < 8; ++take)
		{
			synth::Random rng(take + 1);
			std::vector<float> in(end), l(end), r(end);
			for (size_t i = 0; i < stop; ++i) in[i] = static_cast<float>(0.1 * rng.normal());
			for (const bool use : { false, true })
			{
				// played over while frozen: not to be heard
				if (use)
					for (size_t i = press + static_cast<size_t>(0.1 * sr); i < release - static_cast<size_t>(sr); ++i) in[i] = static_cast<float>(0.1 * rng.normal());
				Reverb rev;
				start(rev, *open, sr);
				for (size_t i = 0; i < end; i += block)
				{
					if (use && i == press) rev.setDesign(frozen.get());
					if (use && i == release) rev.setDesign(open.get());
					rev.process(in.data() + i, in.data() + i, l.data() + i, r.data() + i, block);
				}
				auto& p = use ? held : plain;
				for (size_t i = 0; i < end; ++i) p[i] += static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i];
			}
		}
		auto db = [&](const std::vector<double>& _p, size_t _at, double _from, double _to) {
			double e = 0;
			const size_t a = _at + static_cast<size_t>(static_cast<long>(_from * sr)), b = _at + static_cast<size_t>(static_cast<long>(_to * sr));
			for (size_t i = a; i < b; ++i) e += _p[i];
			return 10 * std::log10(e / static_cast<double>(b - a) + 1e-30);
		};
		const double at = db(plain, press, -0.05, 0.05);	// the tail around the press, had it not been pressed
		const double early = db(held, press, 0.5, 1.5) - at, late = db(held, release, -1, 0) - at;
		check(std::abs(early) < 1.5, "freeze: holds the tail at the level it was pressed at (dB)", early);
		check(std::abs(late - early) < 0.5, "freeze: the same level 10 s on, whatever is played over it (dB)", late - early);
		const double step = db(held, release, 0, 0.02) - db(held, release, -0.5, 0);
		check(std::abs(step) < 1.5, "freeze: let go without a step (dB)", step);
		check(db(held, release, 0.4, 0.5) - db(held, release, -0.5, 0) < -5, "freeze: and then it decays (dB)", db(held, release, 0.4, 0.5) - db(held, release, -0.5, 0));
	}

	// the bank that runs the graphic EQs plays what was designed, in every lane
	void geqBank()
	{
		const double sr = 48000;
		synth::Random rng(3);
		std::array<Geq, 16> geqs;
		for (auto& g : geqs)
		{
			BandArray gains{};
			for (double& v : gains) v = -30 * rng.uniform();
			g = designGeq(gains, sr, true);
		}
		GeqBank<16, kBands> bank;
		bank.setCoefficients(geqs);
		const size_t n = 1 << 16;
		std::vector<double> h(n * 16, 0.0);
		for (size_t l = 0; l < 16; ++l) h[l] = 1;
		for (size_t off = 0; off < n; off += 100) bank.process(&h[off * 16], std::min<size_t>(100, n - off));
		double worst = 0;
		Fft<double> fft(n);
		for (size_t l = 0; l < 16; ++l)
		{
			std::vector<std::complex<double>> s(n);
			for (size_t i = 0; i < n; ++i) s[i] = h[i * 16 + l];
			fft.transform(s.data(), false);
			for (size_t bin = 20; bin < n / 2; bin = bin * 5 / 4)
				worst = std::max(worst, std::abs(20 * std::log10(std::abs(s[bin])) - geqs[l].responseDb(static_cast<double>(bin) * sr / static_cast<double>(n), sr)));
		}
		check(worst < 1e-6, "graphic EQ: the bank plays the designed response in every lane (dB)", worst);
	}

	// asleep after a silence, the reverb wakes as if it had run all along, and not before its tail is out
	void sleep()
	{
		Fit f;
		std::string err;
		synth::NoiseSpec s;
		s.seconds = 1;
		s.t60 = [](double) { return 0.3; };
		if (!fitImpulseResponse(synth::bandNoise(s), f, err)) { check(false, "sleep: fit"); return; }
		const double sr = 48000;
		const auto d = buildDesign(f, Controls{}, sr);
		Controls c;
		c.size = 1.3;
		c.decay = 1.5;
		c.modDepthMs = 0.5;
		const auto later = buildDesign(f, c, sr);
		const size_t second = static_cast<size_t>(sr), gap = 8 * second, n = gap + second;
		std::vector<float> in(n, 0.0f), l(n), r(n);
		in[0] = in[gap] = 1;
		Reverb rev;
		rev.prepare(sr);
		rev.setDesign(d.get());
		rev.setPredelay(0.5);
		rev.setLevels(1, 0);
		rev.reset();
		// Late off at first: the network plays on unheard, and has to be there when it comes up
		const size_t up = static_cast<size_t>(0.65 * sr) / 100 * 100;
		for (size_t off = 0; off < n; off += 100)
		{
			if (off == up) rev.setLevels(0.5f, 0.5f);
			if (off == gap / 100 * 100 - 100)	// asleep: there at once, no glide left to hear later
			{
				rev.setLevels(1, 1);
				rev.setDesign(later.get());
			}
			rev.process(&in[off], &in[off], &l[off], &r[off], std::min<size_t>(100, n - off));
		}
		double tail = 0, worst = 0, peak = 0;
		for (size_t i = up; i < up + second / 4; ++i) tail = std::max(tail, static_cast<double>(std::abs(l[i])));
		check(tail > 1e-4, "sleep: not while the network still plays, heard or not (peak)", tail);
		check(l[gap - 1] == 0 && r[gap - 1] == 0, "sleep: silent once the tail is gone");
		const wav::Audio want = renderImpulse(*later, 0.5, second);
		for (size_t i = 0; i < second; ++i)
		{
			worst = std::max(worst, static_cast<double>(std::abs(l[gap + i] - want.channels[0][i])));
			peak = std::max(peak, static_cast<double>(std::abs(want.channels[0][i])));
		}
		check(worst < 1e-5 * peak, "sleep: wakes with the first sample, its controls where they were set, and plays the same (error / peak)", worst / peak);
	}

	void outputStage()
	{
		const double sr = 48000;
		const size_t n = 48000;
		synth::Random rng(5);
		std::vector<float> l(n), r(n), silence(n, 0.0f);
		for (size_t i = 0; i < n; ++i) { l[i] = static_cast<float>(rng.uniform() - 0.5); r[i] = static_cast<float>(rng.uniform() - 0.5); }
		auto run = [&](const OutputControls& _c, std::vector<float> _l, std::vector<float> _r, const std::vector<float>& _dry)
		{
			OutputStage o;
			o.set(_c);
			o.prepare(sr);
			for (size_t off = 0; off < _l.size(); off += 100)	// not a multiple of its own step
				o.process(&_dry[off], &_dry[off], &_l[off], &_r[off], std::min<size_t>(100, _l.size() - off));
			return std::make_pair(_l, _r);
		};

		const auto same = run(OutputControls{}, l, r, l);
		check(same.first == l && same.second == r, "output: passes bit for bit at the defaults");

		auto gainAt = [&](const OutputControls& _c, double _hz)
		{
			std::vector<float> s(n);
			for (size_t i = 0; i < n; ++i) s[i] = static_cast<float>(0.5 * std::sin(2 * M_PI * _hz * static_cast<double>(i) / sr));
			const auto y = run(_c, s, s, silence);
			double in = 0, out = 0;
			for (size_t i = n / 2; i < n; ++i) { in += s[i] * s[i]; out += y.first[i] * y.first[i]; }
			return 10 * std::log10(out / in);
		};
		OutputControls lc, hc;
		lc.lowCutHz = 200;
		hc.highCutHz = 4000;
		check(std::abs(gainAt(lc, 200) + 3.01) < 0.1, "output: Low cut 3 dB down at its frequency", gainAt(lc, 200));
		check(std::abs(gainAt(lc, 50) + 24.1) < 0.5, "output: Low cut 24 dB down two octaves below", gainAt(lc, 50));
		check(std::abs(gainAt(hc, 4000) + 3.01) < 0.1, "output: High cut 3 dB down at its frequency", gainAt(hc, 4000));
		check(std::abs(gainAt(hc, 200)) < 0.05, "output: High cut leaves what is below alone", gainAt(hc, 200));

		for (double w : { 0.0, 2.0 })
		{
			OutputControls c;
			c.width = w;
			const auto y = run(c, l, r, silence);
			double mono = 0, side = 0;
			for (size_t i = 0; i < n; ++i)
			{
				mono = std::max(mono, std::abs(static_cast<double>(y.first[i]) + y.second[i] - l[i] - r[i]));
				side = std::max(side, std::abs((static_cast<double>(y.first[i]) - y.second[i]) - w * (static_cast<double>(l[i]) - r[i])));
			}
			check(mono < 1e-6 && side < 1e-6, w == 0 ? "output: Width 0 is mono, the mono sum unchanged" : "output: Width 200% doubles the side, the mono sum unchanged", mono);
		}

		// ducking: half a second of loud dry, then none; the wet a constant, so it shows the gain
		OutputControls d;
		d.duckDb = 12;
		d.duckReleaseSec = 0.3;
		std::vector<float> dry(n, 0.0f), one(n, 1.0f);
		for (size_t i = 0; i < n / 2; ++i) dry[i] = static_cast<float>(0.5 * std::sin(2 * M_PI * 440 * static_cast<double>(i) / sr));
		const auto y = run(d, one, one, dry).first;
		auto db = [&](double _sec) { return 20 * std::log10(y[static_cast<size_t>(_sec * sr)]); };
		check(std::abs(db(0.45) + 12) < 0.1, "output: ducks by its amount while the dry plays (dB)", db(0.45));
		check(db(0.55) < -6 && db(0.85) > -2, "output: back within its release time (dB left)", db(0.85));

		// turned while it plays: no step in the signal larger than the signal's own
		{
			OutputStage o;
			o.prepare(sr);
			std::vector<float> a(n), b(n);
			for (size_t i = 0; i < n; ++i) a[i] = b[i] = static_cast<float>(0.5 * std::sin(2 * M_PI * 100 * static_cast<double>(i) / sr));
			for (size_t off = 0, k = 0; off < n; off += 480, ++k)
			{
				OutputControls c;
				if ((k / 10) % 2) { c.lowCutHz = 1000; c.highCutHz = 1000; c.width = 0; c.duckDb = 24; }
				o.set(c);
				o.process(a.data() + off, b.data() + off, a.data() + off, b.data() + off, 480);
			}
			double step = 0;
			for (size_t i = 1; i < n; ++i) step = std::max(step, static_cast<double>(std::abs(a[i] - a[i - 1])));
			check(step < 2 * 0.5 * 2 * M_PI * 100 / sr, "output: no clicks when everything is switched (largest step)", step);
		}
	}

	// a fit knows its IR: by the hash, or without one by its early part
	void sameIr()
	{
		synth::NoiseSpec s;
		s.seconds = 1;
		const wav::Audio ir = synth::bandNoise(s);
		wav::Audio tail = ir, rate = ir, mono = ir;
		tail.channels[1].back() += 1e-6f;
		rate.rate = 44100;
		mono.channels.pop_back();
		const std::string h = wav::hash(ir);
		check(h.size() == 16 && h == wav::hash(ir) && h != wav::hash(tail) && h != wav::hash(rate) && h != wav::hash(mono), "hash: another for one sample, the rate or the channels");

		Fit f;
		std::string e;
		check(fitImpulseResponse(ir, f, e) && f.irHash == h && f.fitter == kFitterVersion, "a fit has the hash of its IR and the version of the fitter");
		check(madeFrom(f, ir) && !madeFrom(f, tail), "made from this IR, not from one with another tail");

		Fit old = f;
		old.irHash.clear();
		old.fitter = 0;
		wav::Audio early = ir, cut = ir;
		early.channels[0][static_cast<size_t>(std::llround(f.onsetSec * f.rate)) + 10] += 1e-3f;
		for (auto& c : cut.channels) c.resize(f.early[0].size() / 2);
		check(madeFrom(old, ir) && !madeFrom(old, early) && !madeFrom(old, rate) && !madeFrom(old, cut) && !madeFrom(old, wav::Audio{}), "without a hash: by the early part");
		json::Value v;
		Fit back;
		const std::string js = json::stringify(toJson(old));
		check(js.find("irHash") == std::string::npos && js.find("fitter") == std::string::npos && json::parse(js, v) && fromJson(v, back) && back.fitter == 0 && back.irHash.empty(),
			"a fit from before there were these is stored as it was");
	}

	// a damaged fit file is not a fit: said so by the answer, whatever is in it
	void damagedJson()
	{
		json::Value v;
		const bool good = json::parse("\"caf\\u00e9\"", v) && v.str == "caf\xC3\xA9";
		bool bad = false;
		for (const char* text : { "\"\\uZZZZ\"", "\"\\u12G4\"", "\"\\u+0e9\"", "\"\\u 0e9\"", "\"\\u00\"" }) bad = bad || json::parse(text, v);
		check(good && !bad, "JSON: a \\u escape is four hex digits, and anything else is not read");
	}

	// what a fit shows of itself while it runs (FitView, for the picture of it in the plugin): the IR's decay first, then every
	// network with its own, the better half going on each round, and at the end the one left is the fit
	void watching()
	{
		synth::NoiseSpec room;
		room.seconds = 1.5;
		room.t60 = [](double _hz) { return _hz < 200 ? 0.7 : _hz < 4000 ? 0.55 : 0.3; };
		room.seed = 5;
		std::vector<FitView> seen;
		FitOptions o;
		o.view = [&](const FitView& _v) { seen.push_back(_v); };
		Fit f;
		std::string err;
		if (!fitImpulseResponse(synth::bandNoise(room), f, err, o) || seen.empty()) { check(false, ("view: fit " + err).c_str()); return; }
		const int starts = static_cast<int>(std::lround(o.tuning.starts));
		const FitView& first = seen.front();
		bool none = static_cast<int>(first.searches.size()) == starts;
		for (const auto& s : first.searches) none = none && s.passes == 0 && s.in;
		check(none && first.target == f.targetT60 && first.valid == f.valid, "view: first the IR's decay, and every network, none run yet", static_cast<double>(first.searches.size()));
		// how many are in: halved round by round, down to one
		std::vector<int> rounds;
		bool measured = true;
		for (const auto& v : seen)
		{
			int in = 0;
			for (const auto& s : v.searches)
			{
				in += s.in ? 1 : 0;
				for (int k = 0; k < kBands && s.passes > 0; ++k) measured = measured && s.t60[k] > 0;
			}
			if (rounds.empty() || in != rounds.back()) rounds.push_back(in);
		}
		bool halved = !rounds.empty() && rounds.front() == starts && rounds.back() == 1;
		for (size_t i = 1; i < rounds.size(); ++i) halved = halved && rounds[i] == (rounds[i - 1] + 1) / 2;
		check(halved, "view: the better half goes on, round by round, to one", static_cast<double>(rounds.size()));
		check(measured, "view: a network that has run has a decay in every octave");
		const FitView& last = seen.back();
		const auto left = std::find_if(last.searches.begin(), last.searches.end(), [](const FitView::Search& _s) { return _s.in; });
		check(left != last.searches.end() && left->t60 == f.modelT60 && left->passes == f.iterations, "view: the one left at the end is the fit");
	}
}

int main()
{
	damagedJson();
	aiff();
	sameIr();
	outputStage();
	geqBank();
	sleep();
	freeze(0);
	freeze(0.5);
	turning();
	sweeping();
	shimmer();
	shorten();
	decayControls();
	analyserFlat();
	analyserHall();
	analyserNoise();
	yardstick();
	manyKinds();
	watching();
	realRooms();
	{
		// the spread estimate against a real second take of the same hall
		synth::NoiseSpec other;
		other.seed = 2;
		const Report takes = compare(synth::bandNoise(synth::NoiseSpec{}), synth::bandNoise(other), false);
		std::printf("two takes of the same hall:\n%s", takes.text().c_str());
		double excess = 0;
		for (const auto& b : takes.bands)
			if (b.valid) excess = std::max(excess, b.edcErrorDb - b.edcToleranceDb(1.0));
		check(excess <= 0, "spread estimate: two takes differ no more than 1.5x the estimate", excess);
	}
	roundTrip("noise hall", synth::bandNoise(synth::NoiseSpec{}));
	{
		synth::NoiseSpec room;
		room.seconds = 1.5;
		room.t60 = [](double _hz) { return _hz < 200 ? 0.7 : _hz < 4000 ? 0.55 : 0.3; };
		room.correlation = 0.6;
		room.seed = 3;
		roundTrip("noise room", synth::bandNoise(room));
	}
	roundTrip("reference network", synth::refNetwork());
	return checked();
}
