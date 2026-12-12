#include "FitLibrary.h"

#include "FactoryData.h"
#include "fit/Fit.h"

namespace FitLibrary
{
	namespace
	{
		constexpr double g_maxSeconds = 30.0;
		juce::File g_folder;

		juce::File fileFor(const juce::String& _name)
		{
			return folder().getChildFile(juce::File::createLegalFileName(_name) + ".json");
		}

		juce::File introducedFile() { return folder().getSiblingFile("introduced"); }

		juce::File irFileFor(const juce::String& _name)
		{
			return folder().getChildFile(juce::File::createLegalFileName(_name) + ".ir.wav");
		}

		// whether the fit saved under this name is of this IR
		bool isOf(const reverbatim::Fit& _saved, const juce::String& _name, const reverbatim::wav::Audio& _ir)
		{
			// one without a hash only knows the start of its IR: the copy kept beside it, if it is that, knows the rest
			reverbatim::wav::Audio kept;
			if (_saved.irHash.empty() && readIr(irFileFor(_name), kept).isEmpty() && reverbatim::madeFrom(_saved, kept))
				return reverbatim::wav::hash(kept) == reverbatim::wav::hash(_ir);
			return reverbatim::madeFrom(_saved, _ir);
		}
	}

	void setFolder(const juce::File& _f) { g_folder = _f; }

	juce::File folder()
	{
		if (g_folder != juce::File()) return g_folder;
#if JUCE_MAC
		return juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Library/Reverbatim/fits");
#else
		return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Reverbatim/fits");
#endif
	}

	juce::StringArray names()
	{
		auto files = folder().findChildFiles(juce::File::findFiles, false, "*.json");
		std::sort(files.begin(), files.end(), [](const juce::File& _a, const juce::File& _b)
		{
			return _a.getLastModificationTime() > _b.getLastModificationTime();
		});
		juce::StringArray out;
		for (const auto& f : files) out.add(f.getFileNameWithoutExtension());
		return out;
	}

	bool save(const reverbatim::Fit& _fit)
	{
		if (!folder().createDirectory()) return false;
		const auto file = fileFor(_fit.name);
		const bool again = file.existsAsFile();
		const auto made = file.getLastModificationTime();
		if (!file.replaceWithText(reverbatim::json::stringify(reverbatim::toJson(_fit)))) return false;
		if (again) file.setLastModificationTime(made);	// keeps its place in the menu
		return true;
	}

	juce::String load(const juce::String& _name, reverbatim::Fit& _fit)
	{
		const auto error = parse(fileFor(_name).loadFileAsString(), _fit);
		// its own name may have characters a file name cannot; a file renamed by hand goes by its new one
		if (error.isEmpty() && fileFor(juce::String(_fit.name)) != fileFor(_name)) _fit.name = _name.toStdString();
		return error;
	}

	juce::String parse(const juce::String& _json, reverbatim::Fit& _fit)
	{
		reverbatim::json::Value v;
		if (!reverbatim::json::parse(_json.toStdString(), v)) return "damaged, or not a fit";
		if (reverbatim::fromJson(v, _fit)) return {};
		const juce::String format(v.getString("format"));
		const bool newer = (format.startsWith("reverbatim-") && format.fromFirstOccurrenceOf("-", false, false).getIntValue() > reverbatim::kFitFormat) || v.getNumber("fitter", 0) > reverbatim::kFitterVersion;
		return newer ? "made with a newer version of Reverbatim" : "damaged, or not a fit";
	}

	Place placeFor(const juce::String& _name, const reverbatim::wav::Audio& _ir)
	{
		for (int n = 1;; ++n)
		{
			// shortened: a file name is cut at 128 characters, and the number must not be what goes
			const juce::String name = n == 1 ? _name : _name.substring(0, 100) + " " + juce::String(n);
			if (!fileFor(name).existsAsFile()) return { name, {} };
			reverbatim::Fit f;
			if (load(name, f).isEmpty() && isOf(f, name, _ir)) return { name, std::move(f) };
		}
	}

	const std::vector<Factory>& factory()
	{
		static const std::vector<Factory> list = {
			{ "small_club", "Small Club", "Dabadaba, San Sebasti\xc3\xa1n", "Recorded by Gus\xc3\xb3 and Serra, CC0" },
			{ "theatre", "Theatre", "Sommertheater, Detmold", "Recorded by Amengual Gar\xc3\xad, Sahin, Eddy and Kob, CC BY 4.0" },
			{ "chamber_hall", "Chamber Hall", "Brahmssaal, Detmold", "Recorded by Amengual Gar\xc3\xad, Sahin, Eddy and Kob, CC BY 4.0" },
			{ "concert_hall", "Concert Hall", "Konzerthaus, Detmold", "Recorded by Amengual Gar\xc3\xad, Sahin, Eddy and Kob, CC BY 4.0" },
			{ "church", "Church", "Sanagustin, Azpeitia", "Recorded by Gus\xc3\xb3 and Serra, CC0" } };
		return list;
	}

	bool loadFactory(const juce::String& _id, reverbatim::Fit& _fit)
	{
		for (const auto& s : factory())
		{
			if (_id != s.id) continue;
			int size = 0;
			const char* data = FactoryData::getNamedResource((_id + "_json").toRawUTF8(), size);
			if (!data || parse(juce::String::fromUTF8(data, size), _fit).isNotEmpty()) return false;
			_fit.name = s.name;
			_fit.factory = s.id;
			return true;
		}
		return false;
	}

	const reverbatim::wav::Audio& sample(int _which)
	{
		auto read = [](const char* _data, int _size)
		{
			reverbatim::wav::Audio a;
			readIr(std::make_unique<juce::MemoryInputStream>(_data, static_cast<size_t>(_size), false), a);
			return a;
		};
		if (_which == 1) { static const auto drums = read(FactoryData::drums_flac, FactoryData::drums_flacSize); return drums; }
		if (_which == 2) { static const auto vocal = read(FactoryData::vocal_flac, FactoryData::vocal_flacSize); return vocal; }
		static const auto piano = read(FactoryData::piano_flac, FactoryData::piano_flacSize);
		return piano;
	}

	bool introduced() { return introducedFile().existsAsFile(); }
	void setIntroduced() { introducedFile().create(); }

	bool saveIr(const juce::String& _name, const reverbatim::wav::Audio& _ir)
	{
		return folder().createDirectory() && reverbatim::wav::write(irFileFor(_name).getFullPathName().toStdString(), _ir);
	}

	bool loadIr(const reverbatim::Fit& _fit, reverbatim::wav::Audio& _ir)
	{
		if (!_fit.factory.empty())
		{
			int size = 0;
			const char* data = FactoryData::getNamedResource((_fit.factory + "_wav").c_str(), size);
			return data && readIr(std::make_unique<juce::MemoryInputStream>(data, static_cast<size_t>(size), false), _ir).isEmpty()
				&& reverbatim::madeFrom(_fit, _ir);	// a project may have the fit of a recording since replaced
		}
		if (readIr(irFileFor(_fit.name), _ir).isEmpty() && reverbatim::madeFrom(_fit, _ir)) return true;
		if (_fit.irHash.empty()) return false;
		// a project from another computer, or from before its IR was fitted here: this one may have it under another name
		for (const auto& name : names())
			if (fileFor(name).loadFileAsString().contains(juce::String(_fit.irHash))
				&& readIr(irFileFor(name), _ir).isEmpty() && reverbatim::madeFrom(_fit, _ir)) return true;
		return false;
	}

	juce::String readIr(std::unique_ptr<juce::InputStream> _in, reverbatim::wav::Audio& _out)
	{
		juce::AudioFormatManager formats;
		formats.registerBasicFormats();
		std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(std::move(_in)));
		if (!reader) return "not an audio file this plugin reads (WAV, AIFF, FLAC, Ogg)";
		if (reader->sampleRate < 8000) return "sample rate too low";
		const auto frames = static_cast<int>(std::min<juce::int64>(reader->lengthInSamples, static_cast<juce::int64>(g_maxSeconds * reader->sampleRate)));
		if (frames <= 0) return "the file holds no audio";
		const int channels = static_cast<int>(std::min<unsigned>(2, reader->numChannels));
		juce::AudioBuffer<float> buf(channels, frames);
		if (!reader->read(&buf, 0, frames, 0, true, channels > 1)) return "could not read the audio";
		_out.rate = reader->sampleRate;
		_out.channels.assign(static_cast<size_t>(channels), std::vector<float>(static_cast<size_t>(frames)));
		for (int c = 0; c < channels; ++c)
			std::copy(buf.getReadPointer(c), buf.getReadPointer(c) + frames, _out.channels[static_cast<size_t>(c)].begin());
		return {};
	}

	juce::String readIr(const juce::File& _file, reverbatim::wav::Audio& _out)
	{
		auto in = _file.createInputStream();
		if (!in) return "cannot open " + _file.getFileName();
		return readIr(std::move(in), _out);
	}
}
