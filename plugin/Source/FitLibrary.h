#pragma once
// The user's fits, kept as small JSON files in a folder of this computer (~/.config/Reverbatim/fits on Linux,
// ~/Library/Reverbatim/fits on macOS, %APPDATA%\Reverbatim\fits on Windows), so that every instance and project can
// load them again without the IR. The spaces Reverbatim comes with, and its samples. And reading IR files through JUCE's audio formats.

#include <optional>
#include <vector>

#include <juce_audio_formats/juce_audio_formats.h>

#include "fit/Model.h"
#include "core/Wav.h"

namespace FitLibrary
{
	juce::File folder();
	void setFolder(const juce::File& _f);	// tests: keep their fits out of the user's folder
	juce::StringArray names();	// newest first
	bool save(const reverbatim::Fit& _fit);
	juce::String load(const juce::String& _name, reverbatim::Fit& _fit);	// empty on success, or what is wrong with it
	juce::String parse(const juce::String& _json, reverbatim::Fit& _fit);	// likewise

	// Where the fit of this IR belongs: under the name of its file, or "Hall 2" when "Hall" is the fit of another IR (or one
	// this version cannot read). With the fit that is there, when it is of this very IR
	struct Place
	{
		juce::String name;
		std::optional<reverbatim::Fit> fit;
	};
	Place placeFor(const juce::String& _name, const reverbatim::wav::Audio& _ir);

	// the spaces Reverbatim comes with, compiled in from factory/: each with its fit, and its IR for A/B
	struct Factory
	{
		const char* id;		// the name of its files there; a project keeps it
		const char* name;
		const char* place;	// UTF-8, like the credit: which room it is
		const char* credit;	// whose recording, as its licence asks
	};
	const std::vector<Factory>& factory();	// in the order of the menu: from small to large
	bool loadFactory(const juce::String& _id, reverbatim::Fit& _fit);

	constexpr int g_samples = 3;
	const reverbatim::wav::Audio& sample(int _which);	// the dry loops from sample/, to hear a space with: piano, drums, vocal. Compiled in too, each read at its first call

	// whether this computer has seen the introduction: an empty file next to the folder
	bool introduced();
	void setIntroduced();

	// the whole IR, kept next to its fit for listening to it (A/B against the fitted reverb)
	bool saveIr(const juce::String& _name, const reverbatim::wav::Audio& _ir);
	// only the IR the fit was made from, never another of the same name. Of a factory space: the one compiled in
	bool loadIr(const reverbatim::Fit& _fit, reverbatim::wav::Audio& _ir);

	// WAV, AIFF, FLAC, Ogg: the first two channels, at most 30 s. Empty error on success
	juce::String readIr(std::unique_ptr<juce::InputStream> _in, reverbatim::wav::Audio& _out);
	juce::String readIr(const juce::File& _file, reverbatim::wav::Audio& _out);
}
