// Offline check of the plugin processor: dry before a fit, fit a synthetic IR through the plugin, the decay it
// plays per band, the Decay control, the groups and typed values, a project state round trip, another host rate, the spaces it comes with, the saved
// fits (the same IR again, another of the same name, an older fitter, a newer format), the sample, the introduction, and the CPU it takes.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

#include "../Source/FitLibrary.h"
#include "../Source/PluginProcessor.h"
#include "fit/Analysis.h"
#include "fit/Fit.h"
#include "tests/Check.h"
#include "tools/Synth.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
	void set(ReverbatimProcessor& _p, ReverbatimProcessor::Param _id, float _value)
	{
		auto* p = _p.param(_id);
		p->setValueNotifyingHost(p->convertTo0to1(_value));
	}

	// Blocks of 256 through the plugin, like a host's: _in fills the buffer of each block, _out sees what the plugin made of it.
	// Both are given the number of the block
	const int g_block = 256;
	template <typename In, typename Out> void run(ReverbatimProcessor& _p, int _blocks, In _in, Out _out)
	{
		juce::AudioBuffer<float> buf(2, g_block);
		juce::MidiBuffer midi;
		for (int b = 0; b < _blocks; ++b)
		{
			_in(buf, b);
			_p.processBlock(buf, midi);
			_out(buf, b);
		}
	}
	void silence(juce::AudioBuffer<float>& _buf, int) { _buf.clear(); }
	void unheard(const juce::AudioBuffer<float>&, int) {}
	void click(juce::AudioBuffer<float>& _buf)
	{
		_buf.clear();
		_buf.setSample(0, 0, 1);
		_buf.setSample(1, 0, 1);
	}

	// the wet impulse response: one impulse, mix 100 %, run through processBlock in host-sized blocks
	reverbatim::wav::Audio impulse(ReverbatimProcessor& _p, double _rate, double _seconds)
	{
		// silence first: parameter smoothing settles before the impulse
		run(_p, static_cast<int>(0.2 * _rate / g_block), silence, unheard);
		const int total = static_cast<int>(_seconds * _rate);
		reverbatim::wav::Audio out;
		out.rate = _rate;
		out.channels.assign(2, std::vector<float>(static_cast<size_t>(total)));
		run(_p, (total + g_block - 1) / g_block,
			[](juce::AudioBuffer<float>& _buf, int _b) { if (_b == 0) click(_buf); else _buf.clear(); },
			[&](const juce::AudioBuffer<float>& _buf, int _b)
			{
				const int pos = _b * g_block;
				for (int i = 0; i < g_block && pos + i < total; ++i)
					for (int c = 0; c < 2; ++c) out.channels[static_cast<size_t>(c)][static_cast<size_t>(pos + i)] = _buf.getSample(c, i);
			});
		return out;
	}

	bool waitReady(ReverbatimProcessor& _p)
	{
		for (int i = 0; i < 600; ++i)
		{
			const auto s = _p.status();
			if (s.state == ReverbatimProcessor::State::Ready) return true;
			if (s.state == ReverbatimProcessor::State::Failed) { std::printf("fit failed: %s\n", s.text.toRawUTF8()); return false; }
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		return false;
	}

	double worstT60(const reverbatim::wav::Audio& _a, const reverbatim::Fit& _f, double _scale, int _from, int _to)
	{
		reverbatim::AnalysisOptions o;
		o.teSec = _f.teSec;
		o.noiseFree = true;
		const auto a = reverbatim::analyse(_a, o);
		double worst = 0;
		for (int k = _from; k <= _to; ++k)
			if (_f.valid[k]) worst = std::max(worst, std::abs(a.t60(k) / (_f.targetT60[k] * _scale) - 1));
		return worst * 100;
	}

	template <typename F> bool waitFor(F _done, int _ms = 30000)
	{
		for (int i = 0; i < _ms / 5; ++i)
		{
			if (_done()) return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		return _done();
	}

	struct Instance
	{
		// Live: in a host that plays, at 48 kHz. Offline: in one that renders, where every design is there for the block that
		// needs it; not prepared yet, so that a project can be opened first. Bare: as made, before the host has said anything
		enum How { Live, Offline, Bare };

		std::unique_ptr<juce::AudioProcessor> base{ createPluginFilter() };
		ReverbatimProcessor& p = dynamic_cast<ReverbatimProcessor&>(*base);
		explicit Instance(How _how = Live)
		{
			if (_how == Bare) return;
			p.setPlayConfigDetails(2, 2, 48000, 256);
			if (_how == Offline) p.setNonRealtime(true);
			else p.prepareToPlay(48000, 256);
		}
		int fitter() const { const auto f = p.fit(); return f ? f->fitter : -1; }
		juce::String name() const { const auto f = p.fit(); return f ? juce::String(f->name) : juce::String(); }
		juce::String hash() const { const auto f = p.fit(); return f ? juce::String(f->irHash) : juce::String(); }
		bool is(ReverbatimProcessor::State _s) const { return p.status().state == _s; }
	};

	// the project as the host stores it, and the fit in it
	juce::MemoryBlock project(ReverbatimProcessor& _p)
	{
		juce::MemoryBlock b;
		_p.getStateInformation(b);
		return b;
	}
	juce::String fitIn(const juce::MemoryBlock& _b)
	{
		return juce::AudioProcessor::getXmlFromBinary(_b.getData(), static_cast<int>(_b.getSize()))->getStringAttribute("fit");
	}
	template <typename F> juce::MemoryBlock edited(const juce::MemoryBlock& _b, F _edit)
	{
		auto xml = juce::AudioProcessor::getXmlFromBinary(_b.getData(), static_cast<int>(_b.getSize()));
		_edit(*xml);
		juce::MemoryBlock out;
		juce::AudioProcessor::copyXmlToBinary(*xml, out);
		return out;
	}
	juce::MemoryBlock withFit(const juce::MemoryBlock& _b, const juce::String& _fit)
	{
		return edited(_b, [&](juce::XmlElement& _xml) { _xml.setAttribute("fit", _fit); });
	}
	void open(ReverbatimProcessor& _p, const juce::MemoryBlock& _b) { _p.setStateInformation(_b.getData(), static_cast<int>(_b.getSize())); }

	// as a Reverbatim from before the hash and the fitter's version made it; marked, to tell it from one made again
	reverbatim::Fit aged(reverbatim::Fit _f)
	{
		_f.irHash.clear();
		_f.fitter = 0;
		_f.iterations = 99;
		return _f;
	}
	juce::String text(const reverbatim::Fit& _f) { return juce::String(reverbatim::json::stringify(reverbatim::toJson(_f), -1)); }

	// saved fits: the same IR again, another of the same name, one from an older fitter, one this version cannot read
	void savedFits(const juce::File& _tmp)
	{
		using State = ReverbatimProcessor::State;
		const auto before = FitLibrary::folder();
		const auto lib = _tmp.getChildFile("saved");
		FitLibrary::setFolder(lib);

		reverbatim::synth::NoiseSpec spec;
		spec.seconds = 1.2;
		spec.t60 = [](double _hz) { return _hz < 4000 ? 0.5 : 0.3; };
		const auto one = reverbatim::synth::bandNoise(spec);
		spec.seed = 5;
		const auto two = reverbatim::synth::bandNoise(spec);
		const juce::String hash1(reverbatim::wav::hash(one)), hash2(reverbatim::wav::hash(two));
		auto write = [&](const char* _folder, const juce::String& _name, const reverbatim::wav::Audio& _ir)
		{
			const auto f = _tmp.getChildFile(_folder).getChildFile(_name);
			f.getParentDirectory().createDirectory();
			reverbatim::wav::write(f.getFullPathName().toStdString(), _ir);
			return f;
		};
		const auto file1 = write("a", "Room.wav", one), file2 = write("b", "Room.wav", two);
		auto names = [] { auto n = FitLibrary::names(); n.sort(false); return n.joinIntoString("|"); };
		auto savedAs = [](const juce::String& _name) { reverbatim::Fit f; FitLibrary::load(_name, f); return f; };
		auto kept = [](const reverbatim::Fit& _f) { reverbatim::wav::Audio ir; return FitLibrary::loadIr(_f, ir) ? juce::String(reverbatim::wav::hash(ir)) : juce::String(); };

		// the same IR again: the saved fit, not a new one (which would not have the mark)
		Instance a;
		a.p.fitFile(file1);
		check(waitReady(a.p) && a.hash() == hash1 && a.fitter() == reverbatim::kFitterVersion && names() == "Room", "saved fits: one knows its IR and its fitter");
		const reverbatim::Fit fit1 = *a.p.fit();
		reverbatim::Fit marked = fit1;
		marked.iterations = 77;
		FitLibrary::save(marked);
		lib.getChildFile("Room.ir.wav").deleteFile();
		{
			Instance b;
			b.p.fitFile(file1);
			check(waitReady(b.p) && b.p.fit()->iterations == 77 && b.p.irAvailable(), "the same IR again: its saved fit is used");
			check(kept(fit1) == hash1, "and its IR is kept again where it was gone");
		}

		// another IR of the same name
		const auto project1 = project(a.p);
		{
			Instance b;
			b.p.fitFile(file2);
			check(waitReady(b.p) && b.name() == "Room 2" && b.hash() == hash2 && names() == "Room|Room 2", "another IR of the same name is saved beside the first");
			check(savedAs("Room").iterations == 77 && kept(fit1) == hash1 && kept(*b.p.fit()) == hash2, "each has its own IR for A/B");
			b.p.fitFile(file2);
			check(waitReady(b.p) && b.name() == "Room 2" && names() == "Room|Room 2", "that one again: no third");
			const juce::String longName = juce::String::repeatedString("long ", 40) + "name";
			const auto p1 = FitLibrary::placeFor(longName, one);
			reverbatim::Fit f = fit1;
			f.name = p1.name.toStdString();
			FitLibrary::save(f);
			const auto p2 = FitLibrary::placeFor(longName, two);
			check(p1.name == longName && p2.name != longName && !p2.fit && FitLibrary::placeFor(longName, one).fit, "also when the name is longer than a file's can be");
			for (const auto& j : lib.findChildFiles(juce::File::findFiles, false, "long*")) j.deleteFile();
		}

		// a project never compares with an IR that is not its own
		{
			reverbatim::wav::write(lib.getChildFile("Room.ir.wav").getFullPathName().toStdString(), two);
			Instance b, c;
			open(b.p, project1);
			check(!waitFor([&] { return b.p.irAvailable(); }, 500) && b.hash() == hash1, "a project whose IR was replaced by another: no A/B, rather than a wrong one");
			open(c.p, withFit(project1, text(aged(fit1))));
			check(!waitFor([&] { return c.p.irAvailable(); }, 500) && !c.p.canFitAgain(), "nor with a fit from before there was a hash");
			reverbatim::Fit elsewhere = fit1;
			elsewhere.name = "Elsewhere";
			FitLibrary::save(elsewhere);
			FitLibrary::saveIr("Elsewhere", one);
			Instance d;
			open(d.p, project1);
			check(waitFor([&] { return d.p.irAvailable(); }, 5000) && kept(fit1) == hash1, "its own IR under another name is found");
			lib.getChildFile("Elsewhere.json").deleteFile();
			lib.getChildFile("Elsewhere.ir.wav").deleteFile();
			FitLibrary::saveIr("Room", one);
		}

		// a project with a fit from an older fitter: as it was, until someone asks
		const auto oldProject = withFit(project1, text(aged(fit1)));
		{
			Instance b;
			open(b.p, oldProject);
			check(waitFor([&] { return b.p.canFitAgain(); }, 5000), "an older fit in a project can be made again where its IR is");
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			check(b.fitter() == 0 && b.is(State::Ready) && fitIn(project(b.p)) == fitIn(oldProject), "but not by itself: it plays, and is stored, as it was");
			FitLibrary::save(aged(fit1));
			b.p.fitAgain();
			check(waitReady(b.p) && b.fitter() == reverbatim::kFitterVersion && b.p.fit()->iterations == fit1.iterations && b.hash() == hash1 && !b.p.canFitAgain(), "asked to, it is made again");
			check(savedAs("Room").fitter == reverbatim::kFitterVersion && names() == "Room|Room 2" && b.name() == "Room", "and so is the saved one, in its place");
		}

		// an older one chosen from the menu: plays at once, then is made again
		{
			reverbatim::Fit old = aged(fit1);
			old.name = "Room, old";	// a comma, which its file name cannot have
			FitLibrary::save(old);
			FitLibrary::saveIr("Room, old", one);
			const auto file = lib.getChildFile("Room old.json");
			const juce::Time made(2020, 1, 1, 12, 0);
			file.setLastModificationTime(made);
			Instance b;
			set(b.p, ReverbatimProcessor::Mix, 100);
			b.p.loadSavedFit("Room old");
			check(b.fitter() == 0 && b.is(State::Ready), "an older fit from the menu is there at once");
			const bool began = waitFor([&] { return b.is(State::Fitting) || b.fitter() > 0; });
			float wet = 0;
			run(b.p, 40,
				[](juce::AudioBuffer<float>& _buf, int _i) { if (_i == 20) click(_buf); else _buf.clear(); },
				[&](const juce::AudioBuffer<float>& _buf, int _i) { if (_i > 20) wet = std::max(wet, _buf.getMagnitude(0, g_block)); });
			check(began && wet > 1e-4f, "and plays while it is made again", wet);
			check(waitFor([&] { return b.fitter() == reverbatim::kFitterVersion && b.is(State::Ready); }) && b.name() == "Room, old" && b.p.irAvailable(), "then the new one plays, under the same name");
			check(savedAs("Room old").irHash == fit1.irHash && std::abs((file.getLastModificationTime() - made).inSeconds()) < 5, "saved in place of the old one, where it was in the menu");

			file.deleteFile();
			lib.getChildFile("Room old.ir.wav").deleteFile();
			old.name = "Room";
			lib.getChildFile("Renamed.json").replaceWithText(text(old));
			b.p.loadSavedFit("Renamed");
			check(waitFor([&] { return b.fitter() == 0 && b.is(State::Ready); }) && b.name() == "Renamed", "a file renamed by hand goes by its new name");
			lib.getChildFile("Renamed.json").deleteFile();
		}
		{
			reverbatim::Fit old = aged(fit1);
			old.name = "Alone";
			FitLibrary::save(old);
			Instance b;
			b.p.loadSavedFit("Alone");
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			check(b.fitter() == 0 && b.is(State::Ready) && !b.p.canFitAgain(), "without its IR the older fit stays, without a word");

			// the original dropped again: known by its early part, so no "Alone 2"
			b.p.fitFile(write("c", "Alone.wav", one));
			check(waitReady(b.p) && b.name() == "Alone" && b.hash() == hash1 && !names().contains("Alone 2"), "until the original is dropped again: made again in its place");
			FitLibrary::save(old);
			auto tail = one;	// the same start, another tail: the copy kept beside the fit tells them apart
			tail.channels[0].back() += 0.01f;
			check(FitLibrary::placeFor("Alone", tail).name == "Alone 2" && FitLibrary::placeFor("Alone", one).name == "Alone", "an edited tail is another IR, also to a fit without a hash");
		}

		// whatever is asked for last counts, also while a fit is being made
		{
			reverbatim::Fit old = aged(fit1);
			old.name = "Alone";
			FitLibrary::save(old);
			Instance b;
			auto fitting = [&] { return waitFor([&] { return b.is(State::Fitting); }, 10000); };
			b.p.loadSavedFit("Alone");
			bool ok = fitting();
			b.p.cancelFit();
			check(ok && b.is(State::Ready) && b.fitter() == 0, "cancelled: the older fit goes on");
			std::this_thread::sleep_for(std::chrono::milliseconds(1500));
			check(b.is(State::Ready) && b.fitter() == 0 && savedAs("Alone").fitter == 0 && b.p.canFitAgain(), "and stays");

			b.p.loadSavedFit("Alone");
			ok = fitting();
			open(b.p, project1);
			std::this_thread::sleep_for(std::chrono::milliseconds(1500));
			check(ok && b.is(State::Ready) && b.name() == "Room" && fitIn(project(b.p)) == fitIn(project1), "a project opened meanwhile keeps its own fit");

			b.p.fitFile(write("c", "New.wav", two));
			ok = fitting();
			b.p.loadFactoryFit("church");
			std::this_thread::sleep_for(std::chrono::milliseconds(1500));
			check(ok && b.is(State::Ready) && b.name() == "Church" && waitFor([&] { return b.p.irAvailable(); }, 5000), "a space chosen meanwhile stays");

			Instance c;
			auto unknown = one;	// never fitted: a known one could be there before the cancel
			for (auto& ch : unknown.channels)
				for (auto& v : ch) v *= 0.5f;
			c.p.fitFile(write("d", "Unknown.wav", unknown));
			c.p.cancelFit();
			check(c.is(State::Empty), "cancelled with nothing loaded: empty again");
		}

		// a fit this version cannot read: kept in the project, never overwritten in the library
		{
			const auto newer = fitIn(project1).replace("reverbatim-1", "reverbatim-2"), damaged = fitIn(project1).substring(0, 500);
			for (const auto& t : { newer, damaged })
			{
				Instance b;
				const auto stored = withFit(project1, t);
				open(b.p, stored);
				const bool told = b.is(State::Unreadable) && b.p.status().text.contains(t == newer ? "newer" : "damaged");
				check(told && !b.p.fit() && fitIn(project(b.p)) == t, (juce::String(t == newer ? "a newer" : "a damaged") + " fit in a project: said so, and stored as it was").toRawUTF8());
				b.p.fitFile(file1);
				b.p.cancelFit();
				check(b.is(State::Unreadable) && fitIn(project(b.p)) == t, "also after a fit that was cancelled");
				b.p.loadFactoryFit("theatre");
				check(b.is(State::Ready) && fitIn(project(b.p)).contains("theatre"), "until another is chosen");
				open(b.p, stored);
				open(b.p, withFit(project1, {}));
				check(b.is(State::Empty) && fitIn(project(b.p)).isEmpty(), "and not into the next project");
			}
			const auto file = lib.getChildFile("Future.json");
			file.replaceWithText(newer);
			Instance b;
			check(!b.p.loadSavedFit("Future") && b.is(State::Failed) && b.p.status().text.contains("newer"), "a newer fit in the library: said so");
			b.p.fitFile(write("c", "Future.wav", one));
			check(waitReady(b.p) && b.name() == "Future 2" && file.loadFileAsString() == newer, "and not overwritten");
		}

		// the spaces: made by this fitter. Where this fails, the fitting has changed
		{
			bool current = true;
			for (const auto& s : FitLibrary::factory())
			{
				reverbatim::Fit f;
				reverbatim::wav::Audio ir;
				current = current && FitLibrary::loadFactory(s.id, f) && f.fitter == reverbatim::kFitterVersion && !f.irHash.empty() && FitLibrary::loadIr(f, ir);
			}
			check(current, "the spaces are of this fitter and of their IRs (if not: factory/README.md)");
			reverbatim::Fit f, now;
			reverbatim::wav::Audio ir;
			std::string e;
			FitLibrary::loadFactory("small_club", f);
			double t60 = 1, tone = 100;
			if (FitLibrary::loadIr(f, ir) && reverbatim::fitImpulseResponse(ir, now, e))
			{
				t60 = tone = 0;
				for (size_t k = 0; k < f.fdn.t60.size(); ++k) t60 = std::max(t60, std::abs(now.fdn.t60[k] / f.fdn.t60[k] - 1));
				for (size_t j = 0; j < f.fdn.toneDb[0].size(); ++j) tone = std::max(tone, std::abs(now.fdn.toneDb[0][j] - f.fdn.toneDb[0][j]));
			}
			check(t60 < 0.02 && tone < 0.5, "fitted now, a space comes out the same (if not: raise kFitterVersion, factory/README.md)", tone);

			Instance b;
			const reverbatim::Fit old = aged(f);
			open(b.p, withFit(project1, text(old)));
			const bool can = waitFor([&] { return b.p.canFitAgain(); }, 5000);
			b.p.fitAgain();
			check(can && b.fitter() == reverbatim::kFitterVersion && b.p.fit()->factory == "small_club" && !names().contains("Small Club"), "an older space in a project: again is the one Reverbatim comes with");
		}
		FitLibrary::setFolder(before);
	}

	// noise in, what comes out: both sides, one after the other
	std::vector<float> play(ReverbatimProcessor& _p, double _seconds, float _level, int _seed = 1)
	{
		juce::Random rnd(_seed);
		std::vector<float> out;
		run(_p, static_cast<int>(_seconds * _p.getSampleRate() / g_block),
			[&](juce::AudioBuffer<float>& _buf, int)
			{
				for (int c = 0; c < 2; ++c)
					for (int i = 0; i < g_block; ++i) _buf.setSample(c, i, _level * (rnd.nextFloat() * 2 - 1));
			},
			[&](const juce::AudioBuffer<float>& _buf, int)
			{
				for (int c = 0; c < 2; ++c) out.insert(out.end(), _buf.getReadPointer(c), _buf.getReadPointer(c) + g_block);
			});
		return out;
	}
	// how far two of them are apart at most
	double apart(const std::vector<float>& _a, const std::vector<float>& _b)
	{
		double d = _a.size() == _b.size() ? 0 : 1;
		for (size_t i = 0; i < std::min(_a.size(), _b.size()); ++i) d = std::max(d, static_cast<double>(std::abs(_a[i] - _b[i])));
		return d;
	}
	double apart(const reverbatim::wav::Audio& _a, const reverbatim::wav::Audio& _b)
	{
		double d = 0;
		for (size_t c = 0; c < 2; ++c)
			for (size_t i = 0; i < _a.frames(); ++i) d = std::max(d, static_cast<double>(std::abs(_a.channels[c][i] - _b.channels[c][i])));
		return d;
	}
	double rms(const std::vector<float>& _x)
	{
		double e = 0;
		for (float v : _x) e += static_cast<double>(v) * v;
		return std::sqrt(e / static_cast<double>(std::max<size_t>(1, _x.size())));
	}

	// the sample, in place of the input: the loop itself, at any rate, and nothing of it left behind or in a render
	void sample()
	{
		for (int k = 0; k < FitLibrary::g_samples; ++k)
		{
			const auto& s = FitLibrary::sample(k);
			const bool ok = s.frames() >= 288000 && s.rate == 48000 && s.channels.size() == 1;
			check(ok, "a sample: one channel of at least 6 s at 48 kHz", static_cast<double>(s.frames()));
			if (!ok) return;
			const auto& x = s.channels[0];
			check(rms({ x.end() - 1440, x.end() }) < 1e-4, "silent at its end, where it starts again", k);
		}
		const auto& loop = FitLibrary::sample(0);
		for (double rate : { 48000.0, 44100.0, 96000.0 })
		{
			Instance a;	// nothing fitted: what goes in comes out
			a.p.setPlayConfigDetails(2, 2, rate, 256);
			a.p.prepareToPlay(rate, 256);
			const auto before = a.p.sample().blocks();
			play(a.p, 0.1, 0.1f);
			check(a.p.sample().blocks() == before, "the sample waits to be asked for", rate);
			a.p.sample().setPlaying(true);
			play(a.p, 0.1, 0.1f);	// past the fade
			const double want = rms(loop.channels[0]), got = rms(play(a.p, 12, 0.1f));	// twice round
			check(std::abs(got / want - 1) < 0.01 && a.p.sample().blocks() > before, "it plays in place of the input (level against the file)", got / want);
			a.p.sample().setPlaying(false);
			play(a.p, 0.1, 0.1f);
			const auto after = play(a.p, 0.2, 0.1f);
			Instance b;
			b.p.setPlayConfigDetails(2, 2, rate, 256);
			b.p.prepareToPlay(rate, 256);
			check(apart(after, play(b.p, 0.2, 0.1f)) == 0, "stopped: the input again, to the bit", rate);
		}

		// another one, chosen while it plays: from its beginning, without the input or a click in between
		{
			Instance a;
			a.p.setPlayConfigDetails(2, 2, 48000, 256);
			a.p.prepareToPlay(48000, 256);
			a.p.sample().setPlaying(true);
			play(a.p, 0.4, 0.1f);	// a chord rings
			a.p.sample().choose(2);
			const auto both = play(a.p, 2, 0.1f);
			std::vector<float> out;	// the left side
			for (size_t b = 0; b < both.size(); b += 512) out.insert(out.end(), both.begin() + static_cast<long>(b), both.begin() + static_cast<long>(b) + 256);
			const auto& vocal = FitLibrary::sample(2).channels[0];
			// where it comes in: the fade of the first one, then the silence before its start
			double best = 1;
			for (size_t at = 1440; at < 1440 + 1024 + 256; ++at)
			{
				double d = 0;
				for (size_t i = 0; i < 48000; i += 7) d = std::max(d, static_cast<double>(std::abs(out[at + i] - vocal[i])));
				best = std::min(best, d);
			}
			check(best < 1e-3, "another sample chosen while one plays", best);
			double step = 0;
			for (size_t i = 1; i < 4800; ++i) step = std::max(step, static_cast<double>(std::abs(out[i] - out[i - 1])));
			check(step < 0.03 && a.p.sample().chosen() == 2 && a.p.sample().playing(), "without a click", step);
		}

		// a bounce that starts while it plays, with its tail frozen in the reverb, and without a prepareToPlay
		Instance a;
		a.p.loadFactoryFit("church");
		a.p.sample().setPlaying(true);
		a.p.prepareToPlay(48000, 256);
		play(a.p, 2, 0);
		set(a.p, ReverbatimProcessor::Freeze, 1);
		std::this_thread::sleep_for(std::chrono::milliseconds(500));	// the worker builds the design
		play(a.p, 1, 0);
		a.p.sample().setPlaying(false);
		play(a.p, 1, 0);
		check(rms(play(a.p, 0.5, 0)) > 1e-4, "its tail is held by Freeze");
		a.p.sample().setPlaying(true);
		play(a.p, 0.5, 0);
		a.p.setNonRealtime(true);
		const auto render = play(a.p, 2, 0);
		check(rms(render) == 0, "offline there is neither the sample nor its tail", rms(render));
		a.p.setNonRealtime(false);
		check(rms(play(a.p, 1, 0)) > 1e-3, "and it goes on after the render");
	}

	// the introduction plays over the project: beside a twin that has none, the project must stay the same in every way
	void introduction(const juce::File& _tmp)
	{
		struct Listener : juce::AudioProcessorListener
		{
			int calls = 0;
			void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override { ++calls; }
			void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails&) override { ++calls; }
			void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor*, int) override { ++calls; }
			void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor*, int) override { ++calls; }
		};
		// what its steps do
		auto steps = [](ReverbatimProcessor& _demo)
		{
			_demo.setListenToIr(true);
			_demo.param(ReverbatimProcessor::Decay)->beginChangeGesture();
			set(_demo, ReverbatimProcessor::Decay, 2);
			_demo.param(ReverbatimProcessor::Decay)->endChangeGesture();
			_demo.setListenToIr(false);
			set(_demo, ReverbatimProcessor::Freeze, 1);
		};

		const auto before = FitLibrary::folder();
		FitLibrary::setFolder(_tmp.getChildFile("new computer/fits"));
		const bool first = !FitLibrary::introduced();
		FitLibrary::setIntroduced();
		check(first && FitLibrary::introduced() && FitLibrary::names().isEmpty(), "the introduction is for a computer that has not seen it");

		{
			Instance a, b;
			Listener host;
			for (auto* q : { &a.p, &b.p })
			{
				q->loadFactoryFit("theatre");
				set(*q, ReverbatimProcessor::Mix, 60);
				set(*q, ReverbatimProcessor::Decay, 1.5f);
				set(*q, ReverbatimProcessor::Duck, 6);
				q->setListenToIr(true);
				check(waitFor([&] { return q->irAvailable(); }, 5000), "a project, listening to its IR");
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(500));	// the convolution takes its IR in the background
			for (auto* q : { &a.p, &b.p }) { q->prepareToPlay(48000, 256); play(*q, 1, 0); q->prepareToPlay(48000, 256); }
			a.base->addListener(&host);
			const auto stored = project(a.p);
			const double same = apart(play(a.p, 1, 0.1f), play(b.p, 1, 0.1f));
			check(same == 0, "it and its twin play the same", same);

			auto& demo = a.p.startDemo();
			const bool hall = a.p.demo() == &demo && demo.fit() && demo.fit()->factory == "concert_hall" && demo.param(ReverbatimProcessor::Decay)->getValue() == demo.param(ReverbatimProcessor::Decay)->getDefaultValue();
			check(hall, "the introduction has Concert Hall, as fitted");
			play(a.p, 0.1, 0.1f);
			play(b.p, 0.1, 0.1f);
			steps(demo);
			const auto during = play(a.p, 2, 0.1f, 2), twin = play(b.p, 2, 0.1f, 2);
			check(rms(during) > 1e-3 && apart(during, twin) > 1e-2, "it is heard in place of the project", rms(during));
			check(project(a.p) == stored && a.p.listeningToIr(), "a project saved meanwhile is the project");

			for (auto* q : { &a.p, &b.p }) q->setNonRealtime(true);
			const double rendered = apart(play(a.p, 1, 0.1f, 3), play(b.p, 1, 0.1f, 3));
			check(rendered == 0, "and so is one rendered meanwhile, to the bit", rendered);
			for (auto* q : { &a.p, &b.p }) q->setNonRealtime(false);

			a.p.endDemo();
			check(!a.p.demo(), "at its end the window has the project again");
			play(a.p, 0.3, 0.1f, 4);	// the fade
			play(b.p, 0.3, 0.1f, 4);
			const double after = apart(play(a.p, 1, 0.1f, 5), play(b.p, 1, 0.1f, 5));
			check(after == 0, "afterwards the project plays on as if nothing had been, to the bit", after);
			a.p.startDemo();
			play(a.p, 0.1, 0.1f);
			play(b.p, 0.1, 0.1f);
			a.p.dropDemo();
			const double closed = apart(play(a.p, 1, 0.1f, 6), play(b.p, 1, 0.1f, 6));
			check(closed == 0 && !a.p.demo(), "also when the window closes in the middle of it", closed);
			check(project(a.p) == stored && host.calls == 0, "the host has seen no change", host.calls);
			a.base->removeListener(&host);
		}
		{
			reverbatim::synth::NoiseSpec spec;
			spec.seconds = 1.2;
			const auto file = _tmp.getChildFile("dropped.wav");
			reverbatim::wav::write(file.getFullPathName().toStdString(), reverbatim::synth::bandNoise(spec));
			Instance a, b;
			a.p.startDemo();
			a.p.setPlayConfigDetails(2, 2, 44100, 512);
			a.p.prepareToPlay(44100, 512);
			play(a.p, 0.1, 0);
			const double level = rms(play(a.p, 2, 0));
			check(level > 1e-3 && a.p.demo()->getSampleRate() == 44100, "a new rate in the middle of it", level);
			a.p.setPlayConfigDetails(2, 2, 48000, 256);
			a.p.prepareToPlay(48000, 256);
			a.p.endDemo();
			play(a.p, 0.3, 0.1f);
			check(a.is(ReverbatimProcessor::State::Empty) && apart(play(a.p, 0.5, 0.1f), play(b.p, 0.5, 0.1f)) == 0, "an empty project is empty again");
			a.p.fitFile(file);
			a.p.startDemo();
			const bool fitted = waitReady(a.p);
			a.p.endDemo();
			check(fitted && a.name() == "dropped", "a fit that was running arrives");
		}
		FitLibrary::setFolder(before);
	}

	// What a fixed session plays, as one number per rate. Nothing is checked here: the number is for comparing two builds
	// on one machine, where it must be the same as long as nothing that is heard has changed. Offline, so that every
	// design is there for the block that needs it
	void fingerprint()
	{
		using P = ReverbatimProcessor;
		for (const auto& [rate, space] : { std::pair{ 48000.0, "church" }, { 44100.0, "small_club" } })
		{
			Instance a;
			a.p.setPlayConfigDetails(2, 2, rate, 256);
			a.p.setNonRealtime(true);
			a.p.prepareToPlay(rate, 256);
			const P::AbUse window(a.p);	// the IR runs beside the reverb, as with a window open
			a.p.loadFactoryFit(space);
			const bool ir = waitFor([&] { return a.p.irAvailable(); }, 5000);
			std::this_thread::sleep_for(std::chrono::milliseconds(500));	// the convolution takes its IR in the background
			a.p.prepareToPlay(rate, 256);
			play(a.p, 0.5, 0);
			a.p.prepareToPlay(rate, 256);

			reverbatim::wav::Audio heard;
			heard.rate = rate;
			heard.channels.resize(1);
			int seed = 10;
			auto go = [&](double _seconds, float _level)
			{
				const auto out = play(a.p, _seconds, _level, ++seed);
				heard.channels[0].insert(heard.channels[0].end(), out.begin(), out.end());
			};
			set(a.p, P::Mix, 60);
			go(1, 0.1f);
			for (const auto& [id, v] : { std::pair{ P::Decay, 1.5f }, { P::LowDecay, 1.3f }, { P::Size, 1.3f }, { P::Damping, 20.0f }, { P::ModDepth, 0.5f }, { P::ModRate, 2.0f }, { P::Shimmer, 30.0f } }) set(a.p, id, v);
			go(1, 0.1f);
			for (const auto& [id, v] : { std::pair{ P::LowCut, 200.0f }, { P::HighCut, 6000.0f }, { P::Width, 150.0f }, { P::Duck, 6.0f }, { P::DuckRelease, 200.0f }, { P::DuckShorten, 50.0f },
					{ P::Predelay, 30.0f }, { P::Early, -6.0f }, { P::Late, -3.0f } }) set(a.p, id, v);
			go(1, 0.1f);
			a.p.setListenToIr(true);
			go(1, 0.1f);
			a.p.setListenToIr(false);
			set(a.p, P::Freeze, 1);
			go(1, 0.1f);
			set(a.p, P::Freeze, 0);
			set(a.p, P::DecayOn, 0);
			set(a.p, P::ToneOn, 0);
			set(a.p, P::Mix, 100);
			go(1, 0.1f);
			go(1, 0);	// the tail
			std::printf("fingerprint  %s at %.0f Hz: %s%s\n", space, rate, reverbatim::wav::hash(heard).c_str(), ir ? "" : " (without its IR)");
		}
	}

	// The plugin most of the checks below play on: offline at 48 kHz, with a hall of noise fitted through it like a dropped
	// file. From playsItsDecay() on, each of them finds Mix at 100 % and every other control as fitted, on the reverb and not
	// on the IR, and leaves it so
	struct Fitted
	{
		const double sr = 48000;
		Instance plugin{ Instance::Offline };
		ReverbatimProcessor& p = plugin.p;
		juce::File irFile;
		reverbatim::wav::Audio hall;
		std::shared_ptr<const reverbatim::Fit> f;

		Fitted() { p.prepareToPlay(sr, g_block); }
	};

	// nothing fitted yet
	void passesDry(ReverbatimProcessor& _p)
	{
		juce::AudioBuffer<float> buf(2, 256);
		juce::MidiBuffer midi;
		for (int i = 0; i < 256; ++i) { buf.setSample(0, i, 0.1f * i / 256); buf.setSample(1, i, -0.1f); }
		_p.processBlock(buf, midi);
		check(buf.getSample(0, 100) == 0.1f * 100 / 256 && buf.getSample(1, 7) == -0.1f, "before a fit the signal passes untouched");
	}

	// a synthetic hall, written as a WAV file, fitted through the plugin like a dropped file. False: nothing to go on with
	bool fitHall(Fitted& _h, const juce::File& _tmp)
	{
		_h.irFile = _tmp.getChildFile("hall.wav");
		_h.hall = reverbatim::synth::bandNoise(reverbatim::synth::NoiseSpec{});
		reverbatim::wav::write(_h.irFile.getFullPathName().toStdString(), _h.hall);
		const auto t0 = std::chrono::steady_clock::now();
		_h.p.fitFile(_h.irFile);
		const bool ready = waitReady(_h.p);
		check(ready, "fit through the plugin (seconds)", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
		_h.f = _h.p.fit();
		if (!_h.f) return false;
		check(FitLibrary::names().contains("hall"), "fit saved to the library");
		return true;
	}

	// just fitted, the controls where a new instance has them. What it plays is kept: a restored project must play the same
	reverbatim::wav::Audio playsItsDecay(Fitted& _h)
	{
		set(_h.p, ReverbatimProcessor::Mix, 100);
		auto wet = impulse(_h.p, _h.sr, 3.5);
		check(worstT60(wet, *_h.f, 1, 1, 8) < 5, "plays the IR's decay within 5%, 63 Hz .. 8 kHz", worstT60(wet, *_h.f, 1, 1, 8));
		return wet;
	}

	// A/B: the IR side is the IR itself, at its own time and at the fit's level (the same wet gain)
	void listeningToIr(Fitted& _h)
	{
		ReverbatimProcessor& p = _h.p;
		const double sr = _h.sr;
		const auto& hall = _h.hall;
		check(p.irAvailable(), "the IR is there to listen to after a fit");
		p.setListenToIr(true);
		{
			const float g = static_cast<float>(reverbatim::wetGain(*_h.f, sr));
			const auto conv = impulse(p, sr, 3.5);
			double worst = 0, peak = 0;
			for (int c = 0; c < 2; ++c)
				for (size_t i = 0; i < conv.frames(); ++i)
				{
					worst = std::max(worst, static_cast<double>(std::abs(conv.channels[c][i] - g * hall.channels[c][i])));
					peak = std::max(peak, static_cast<double>(std::abs(g * hall.channels[c][i])));
				}
			check(worst < 1e-3 * peak, "listening to the IR plays the IR exactly (error / peak)", worst / peak);
		}
		p.setListenToIr(false);
	}

	// the IR runs only while there is a window to switch to it from: then it has its tail at the switch, and never an old one
	void abWindow(Fitted& _h)
	{
		ReverbatimProcessor& p = _h.p;
		const double sr = _h.sr;
		const auto& hall = _h.hall;
		const size_t from = static_cast<size_t>(0.4 * sr), to = static_cast<size_t>(0.8 * sr);	// after the switch (0.2 s) and its fade
		auto switched = [&](bool _window)
		{
			std::unique_ptr<ReverbatimProcessor::AbUse> window;
			if (_window) window = std::make_unique<ReverbatimProcessor::AbUse>(p);
			impulse(p, sr, 0.2);	// on the reverb
			p.setListenToIr(true);
			const size_t start = static_cast<size_t>(0.2 * sr);
			double peak = 0;
			run(p, static_cast<int>((to - start + g_block - 1) / g_block), silence, [&](const juce::AudioBuffer<float>& _buf, int _b)
			{
				if (start + static_cast<size_t>(_b) * g_block >= from) peak = std::max(peak, static_cast<double>(_buf.getMagnitude(0, g_block)));
			});
			p.setListenToIr(false);
			impulse(p, sr, 0.1);
			return peak;
		};
		const float g = static_cast<float>(reverbatim::wetGain(*_h.f, sr));
		double want = 0;
		for (size_t c = 0; c < 2; ++c)
			for (size_t i = from; i < to; ++i) want = std::max(want, static_cast<double>(std::abs(g * hall.channels[c][i])));
		const double withOne = switched(true), without = switched(false);
		check(std::abs(withOne / want - 1) < 0.1, "A/B with the window open: the IR has its tail when it is switched to (peak, 1 = the IR's)", withOne / want);
		check(without < 1e-6, "A/B without one: it starts from silence, not from what it last played", without);
	}

	// the mix keeps the loudness: mono noise in, the level at 0, 50 and 100 % within 1.5 dB of each other
	void mixLoudness(Fitted& _h)
	{
		ReverbatimProcessor& p = _h.p;
		auto level = [&](float _mix)
		{
			set(p, ReverbatimProcessor::Mix, _mix);
			juce::Random rnd(7);
			double e = 0, n = 0;
			const int blocks = static_cast<int>(4 * _h.sr / g_block);
			run(p, blocks,
				[&](juce::AudioBuffer<float>& _buf, int)
				{
					for (int i = 0; i < g_block; ++i) _buf.setSample(0, i, rnd.nextFloat() * 0.2f - 0.1f);
					_buf.copyFrom(1, 0, _buf, 0, 0, g_block);	// centred, like most of a mix (the reverb's input is mono)
				},
				[&](const juce::AudioBuffer<float>& _buf, int _b)
				{
					if (_b < blocks / 2) return;	// the tail builds up first
					for (int c = 0; c < 2; ++c)
						for (int i = 0; i < g_block; ++i) { e += _buf.getSample(c, i) * _buf.getSample(c, i); ++n; }
				});
			return 10 * std::log10(e / n);
		};
		const double l0 = level(0), l50 = level(50), l100 = level(100);
		const double spread = std::max({ l0, l50, l100 }) - std::min({ l0, l50, l100 });
		check(spread < 1.5, "Mix holds the loudness, 0 .. 100 % (dB spread)", spread);
		set(p, ReverbatimProcessor::Mix, 100);
	}

	void decayTwice(Fitted& _h)
	{
		set(_h.p, ReverbatimProcessor::Decay, 2);
		const auto slow = impulse(_h.p, _h.sr, 6);
		check(worstT60(slow, *_h.f, 2, 4, 8) < 5, "Decay 2x: twice the decay within 5%, 500 Hz .. 8 kHz", worstT60(slow, *_h.f, 2, 4, 8));
		set(_h.p, ReverbatimProcessor::Decay, 1);
	}

	// each group: moving its knobs is heard, switching it off plays the fit again, to the bit
	void groups(Fitted& _h)
	{
		ReverbatimProcessor& p = _h.p;
		struct Group { ReverbatimProcessor::Param on; const char* name; std::vector<std::pair<ReverbatimProcessor::Param, float>> knobs; };
		const Group all[] = {
			{ ReverbatimProcessor::DecayOn, "Decay", { { ReverbatimProcessor::Decay, 1.5f }, { ReverbatimProcessor::LowDecay, 1.5f }, { ReverbatimProcessor::Damping, 20 } } },
			{ ReverbatimProcessor::SpaceOn, "Space", { { ReverbatimProcessor::Predelay, 30 }, { ReverbatimProcessor::Size, 1.4f } } },
			{ ReverbatimProcessor::BalanceOn, "Balance", { { ReverbatimProcessor::Early, -12 }, { ReverbatimProcessor::Late, -6 } } },
			{ ReverbatimProcessor::ToneOn, "Tone & width", { { ReverbatimProcessor::LowCut, 200 }, { ReverbatimProcessor::HighCut, 4000 }, { ReverbatimProcessor::Width, 50 } } },
			{ ReverbatimProcessor::MotionOn, "Motion", { { ReverbatimProcessor::ModDepth, 0.5f }, { ReverbatimProcessor::ModRate, 2 } } },
			{ ReverbatimProcessor::MotionOn, "Motion, Shimmer alone", { { ReverbatimProcessor::Shimmer, 50 } } },
			{ ReverbatimProcessor::DuckOn, "Ducking", { { ReverbatimProcessor::Duck, 12 }, { ReverbatimProcessor::DuckRelease, 500 } } },
			{ ReverbatimProcessor::DuckOn, "Ducking, Shorten alone", { { ReverbatimProcessor::DuckShorten, 75 } } } };
		auto fromSilence = [&]
		{
			p.prepareToPlay(_h.sr, g_block);	// so two runs can be compared sample by sample
			return impulse(p, _h.sr, 1);
		};
		const auto plain = fromSilence();
		for (const auto& g : all)
		{
			for (const auto& [id, v] : g.knobs) set(p, id, v);
			const double moved = apart(fromSilence(), plain);
			set(p, g.on, 0);
			const double off = apart(fromSilence(), plain);
			check(moved > 1e-3 && off == 0, (juce::String(g.name) + ": heard when on, the fit to the bit when off").toRawUTF8(), moved);
			set(p, g.on, 1);
			for (const auto& k : g.knobs) p.param(k.first)->setValueNotifyingHost(p.param(k.first)->getDefaultValue());
		}
	}

	// the cuts and the width act on the IR side of the A/B too
	void widthOnIr(Fitted& _h)
	{
		ReverbatimProcessor& p = _h.p;
		p.setListenToIr(true);
		set(p, ReverbatimProcessor::Width, 0);
		const auto mono = impulse(p, _h.sr, 0.5);
		double side = 0;
		for (size_t i = 0; i < mono.frames(); ++i) side = std::max(side, static_cast<double>(std::abs(mono.channels[0][i] - mono.channels[1][i])));
		check(side < 1e-6, "Width 0 makes the IR mono as well", side);
		set(p, ReverbatimProcessor::Width, 100);
		p.setListenToIr(false);
		impulse(p, _h.sr, 0.1);
	}

	// values as they are typed, and as they are shown. Nothing is set: any instance will do
	void typedAndShown(ReverbatimProcessor& _p)
	{
		struct Typed { ReverbatimProcessor::Param id; const char* text; float want; };
		const Typed typed[] = {
			{ ReverbatimProcessor::Predelay, "+20 ms", 20 }, { ReverbatimProcessor::Predelay, "0.1 s", 100 }, { ReverbatimProcessor::Decay, "1,5", 1.5f }, { ReverbatimProcessor::Decay, "1.5x", 1.5f },
			{ ReverbatimProcessor::Damping, "-20 %", -20 }, { ReverbatimProcessor::Early, "off", -36 }, { ReverbatimProcessor::Early, "-6 dB", -6 },
			{ ReverbatimProcessor::LowCut, "200", 200 }, { ReverbatimProcessor::LowCut, "off", 20 }, { ReverbatimProcessor::HighCut, "8k", 8000 }, { ReverbatimProcessor::HighCut, "8", 8000 },
			{ ReverbatimProcessor::HighCut, "6.5 kHz", 6500 }, { ReverbatimProcessor::HighCut, "off", 20000 }, { ReverbatimProcessor::HighCut, "99 kHz", 20000 },
			{ ReverbatimProcessor::DuckRelease, "1.5 s", 1500 }, { ReverbatimProcessor::DuckRelease, "250", 250 }, { ReverbatimProcessor::Width, "mono", 0 },
			{ ReverbatimProcessor::Shimmer, "30", 30 }, { ReverbatimProcessor::Shimmer, "off", 0 }, { ReverbatimProcessor::DuckShorten, "75 %", 75 }, { ReverbatimProcessor::DuckShorten, "100", 90 } };
		for (const auto& t : typed)
		{
			auto* q = _p.param(t.id);
			const float v = q->convertFrom0to1(q->getValueForText(t.text));
			check(std::abs(v - t.want) <= 1e-3f * std::max(1.0f, std::abs(t.want)), (q->getName(32) + " typed as \"" + t.text + "\"").toRawUTF8(), v);
		}

		const std::pair<ReverbatimProcessor::Param, std::pair<float, const char*>> shown[] = {
			{ ReverbatimProcessor::Damping, { 16.5697f, "17 %" } }, { ReverbatimProcessor::Predelay, { 33.33f, "+33 ms" } }, { ReverbatimProcessor::LowCut, { 123.4f, "123 Hz" } },
			{ ReverbatimProcessor::HighCut, { 6543, "6.5 kHz" } }, { ReverbatimProcessor::DuckRelease, { 1234, "1.23 s" } }, { ReverbatimProcessor::HighCut, { 20000, "off" } },
			{ ReverbatimProcessor::Shimmer, { 24.6f, "25 %" } }, { ReverbatimProcessor::Shimmer, { 0.2f, "off" } }, { ReverbatimProcessor::DuckShorten, { 0, "off" } } };
		for (const auto& [id, s] : shown)
		{
			const auto text = _p.param(id)->getText(_p.param(id)->convertTo0to1(s.first), 32);
			check(text == s.second, (_p.param(id)->getName(32) + " shown as \"" + text + "\"").toRawUTF8(), s.first);
		}
	}

	// a project from before there were groups: the new parameters at their defaults, wherever they stood.
	// The project is _p's, with what came later taken out of it
	void olderProject(ReverbatimProcessor& _p)
	{
		int removed = 0;
		const auto old = edited(project(_p), [&](juce::XmlElement& _xml)
		{
			for (int i = ReverbatimProcessor::LowDecay; i < ReverbatimProcessor::NumParams; ++i)
				if (auto* e = _xml.getChildByAttribute("id", ReverbatimProcessor::ParamInfo[i].id)) { _xml.removeChildElement(e, true); ++removed; }
		});
		Instance other(Instance::Bare);
		auto& q = other.p;
		for (int i = ReverbatimProcessor::LowDecay; i < ReverbatimProcessor::NumParams; ++i) q.param(static_cast<ReverbatimProcessor::Param>(i))->setValueNotifyingHost(0.3f);
		open(q, old);
		double worst = 0;
		for (int i = ReverbatimProcessor::LowDecay; i < ReverbatimProcessor::NumParams; ++i)
		{
			const auto* a = q.param(static_cast<ReverbatimProcessor::Param>(i));
			worst = std::max(worst, static_cast<double>(std::abs(a->getValue() - a->getDefaultValue())));
		}
		check(removed == ReverbatimProcessor::NumParams - ReverbatimProcessor::LowDecay && worst < 1e-6, "an older project opens with the new controls at their defaults", worst);
	}

	// project state: a new instance plays the same without the IR file, which goes here. _wet: what the first one played
	void restored(Fitted& _h, const reverbatim::wav::Audio& _wet)
	{
		const double sr = _h.sr;
		const auto state = project(_h.p);
		_h.irFile.deleteFile();
		Instance other(Instance::Offline);
		auto& q = other.p;
		open(q, state);
		q.prepareToPlay(sr, g_block);
		for (int i = 0; i < 100 && !q.irAvailable(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
		check(q.irAvailable(), "a restored project finds its IR in the library, for A/B");
		const auto again = impulse(q, sr, 3.5);
		double diff = 0;
		for (int c = 0; c < 2; ++c)
			for (size_t i = 0; i < again.frames(); ++i) diff = std::max(diff, static_cast<double>(std::abs(again.channels[c][i] - _wet.channels[c][i])));
		check(diff < 1e-6, "state round trip plays the same, without the IR", diff);

		q.prepareToPlay(44100, g_block);
		const auto at44 = impulse(q, 44100, 3.5);
		check(worstT60(at44, *_h.f, 1, 1, 8) < 6, "at 44.1 kHz within 6%, 63 Hz .. 8 kHz", worstT60(at44, *_h.f, 1, 1, 8));
	}

	// the spaces that come with Reverbatim: each plays its IR's decay, and has its own IR for A/B, also in a project
	// and also where a fit of the user's has the same name. Of the fitted hall only the fit and the IR are used
	void spaces(const Fitted& _h)
	{
		const double sr = _h.sr;
		const auto& hall = _h.hall;
		const juce::StringArray before = FitLibrary::names();
		reverbatim::Fit users = *_h.f;
		users.name = FitLibrary::factory().front().name;
		FitLibrary::save(users);
		FitLibrary::saveIr(users.name, hall);
		for (const auto& s : FitLibrary::factory())
		{
			Instance one(Instance::Offline), two(Instance::Offline);
			auto& a = one.p;
			auto& b = two.p;
			const bool loaded = a.loadFactoryFit(s.id) && a.fit();
			check(loaded, (juce::String(s.name) + ": loads").toRawUTF8());
			if (!loaded) continue;
			open(b, project(a));
			b.prepareToPlay(sr, g_block);
			const auto g = b.fit();
			reverbatim::wav::Audio ir;
			check(g && g->factory == s.id && juce::String(g->name) == s.name && FitLibrary::loadIr(*g, ir), (juce::String(s.name) + ": a project knows it").toRawUTF8());
			if (!g || ir.frames() == 0) continue;
			for (int i = 0; i < 100 && !b.irAvailable(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
			check(b.irAvailable() && std::abs(static_cast<double>(ir.frames()) / ir.rate - static_cast<double>(hall.frames()) / hall.rate) > 0.01,
				(juce::String(s.name) + ": its own IR for A/B (seconds)").toRawUTF8(), static_cast<double>(ir.frames()) / ir.rate);

			// the fit next to the IR was made from it: the IR measured again gives the same decay
			reverbatim::AnalysisOptions o;
			o.teSec = g->teSec;
			const auto m = reverbatim::analyse(ir, o);
			double moved = 0;
			for (int k = 2; k <= 8; ++k)
				if (g->valid[static_cast<size_t>(k)]) moved = std::max(moved, 100 * std::abs(m.t60(k) / g->targetT60[static_cast<size_t>(k)] - 1));
			check(moved < 2, (juce::String(s.name) + ": the fit is of this IR (percent)").toRawUTF8(), moved);
			set(b, ReverbatimProcessor::Mix, 100);
			const double worst = worstT60(impulse(b, sr, 4), *g, 1, 2, 8);
			check(worst < 6, (juce::String(s.name) + ": plays its decay within 6%, 125 Hz .. 8 kHz").toRawUTF8(), worst);
		}
		check(FitLibrary::names().size() == before.size() + 1, "the spaces stay out of the folder of saved fits");
	}

	// CPU: realtime mode, noise in, 20 s of audio. On a plugin with a fit; it is left playing live, with everything at work
	void cpuShare(ReverbatimProcessor& _p, double _sr)
	{
		_p.setNonRealtime(false);
		set(_p, ReverbatimProcessor::Mix, 35);
		// everything at work
		for (const auto& [id, v] : { std::pair{ ReverbatimProcessor::LowCut, 150.0f }, { ReverbatimProcessor::HighCut, 8000.0f }, { ReverbatimProcessor::Width, 150.0f }, { ReverbatimProcessor::Duck, 6.0f },
				{ ReverbatimProcessor::DuckShorten, 50.0f }, { ReverbatimProcessor::ModDepth, 0.5f }, { ReverbatimProcessor::Shimmer, 50.0f } }) set(_p, id, v);
		// its own loop: only the plugin's share of a block is timed
		juce::AudioBuffer<float> buf(2, 256);
		juce::MidiBuffer midi;
		juce::Random rnd(1);
		const int blocks = static_cast<int>(20 * _sr / 256);
		CpuMeter cpu;	// its own: the plugin has one only in a developer build (REVERBATIM_DEV)
		CpuMeter::Reader meter(cpu);
		const auto c0 = std::chrono::steady_clock::now();
		for (int b = 0; b < blocks; ++b)
		{
			for (int c = 0; c < 2; ++c)
				for (int i = 0; i < 256; ++i) buf.setSample(c, i, rnd.nextFloat() * 0.2f - 0.1f);
			const CpuMeter::Scope scope(cpu, 256 / _sr);
			_p.processBlock(buf, midi);
		}
		const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - c0).count();
		check(secs / 20 < 0.1, "under a tenth of one core at 48 kHz (share of one core)", secs / 20);
		const double shown = meter.percent().value_or(-1);
		check(shown > 0 && shown <= secs / 20 * 100, "the CPU readout agrees (percent)", shown);
		check(!meter.percent(), "the CPU readout is empty when no audio runs", 0);
		bool ok = true;
		for (const auto& [pct, text] : { std::pair{ 123.4, "123 %" }, { 12.3, "12 %" }, { 9.96, "10 %" }, { 1.23, "1.2 %" }, { 0.996, "1.0 %" }, { 0.123, "0.12 %" }, { 0.0123, "0.012 %" } })
			ok = ok && CpuMeter::format(pct) == text;
		check(ok, "the CPU readout has two significant digits", 0);
	}
}

int main()
{
	juce::ScopedJuceInitialiser_GUI gui;
	const auto tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("reverbatim-plugin-test");
	tmp.deleteRecursively();
	tmp.createDirectory();
	FitLibrary::setFolder(tmp.getChildFile("fits"));

	Fitted h;
	passesDry(h.p);
	if (!fitHall(h, tmp)) return 1;
	const auto wet = playsItsDecay(h);
	listeningToIr(h);
	abWindow(h);
	mixLoudness(h);
	decayTwice(h);
	groups(h);
	widthOnIr(h);
	typedAndShown(h.p);
	olderProject(h.p);
	restored(h, wet);
	spaces(h);

	// each with instances of its own
	savedFits(tmp);
	sample();
	introduction(tmp);
	fingerprint();

	cpuShare(h.p, h.sr);

	tmp.deleteRecursively();
	return checked();
}
