#include "SupportAsk.h"

#include <memory>

namespace
{
	constexpr juce::int64 kHour = 60 * 60 * 1000, kDay = 24 * kHour;
	constexpr int kFirstAsk = 10;	// sessions before it asks
	constexpr juce::int64 kFirstWait = 2 * kDay, kLater = 14 * kDay, kUnanswered = kDay;
	constexpr const char* kName = "Reverbatim";	// the prefix of its own keys, beside the labs'

	// read fresh each time, as other plugins write it too, and saved only when asked. The lock's name is PedalLab's
	std::unique_ptr<juce::PropertiesFile> settings()
	{
		static juce::InterProcessLock lock("PedalLabSettings");
		juce::PropertiesFile::Options options;
		options.storageFormat = juce::PropertiesFile::storeAsXML;
		options.millisecondsBeforeSaving = -1;
		options.processLock = &lock;
		const auto dir = SupportAsk::folder();
		dir.createDirectory();
		return std::make_unique<juce::PropertiesFile>(dir.getChildFile("SupportAsk.settings"), options);
	}

	juce::int64 longValue(juce::PropertiesFile& _s, const juce::String& _key) { return _s.getValue(_key).getLargeIntValue(); }
}

juce::File SupportAsk::folder()
{
	auto base = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
#if JUCE_MAC
	base = base.getChildFile("Application Support");
#endif
	return base.getChildFile("60 Cycle");
}

int SupportAsk::opened()
{
	auto s = settings();
	const juce::String lab(kName);
	const auto now = juce::Time::currentTimeMillis();
	int sessions = s->getIntValue(lab + "Sessions");
	if (now - longValue(*s, lab + "LastOpen") >= kHour) s->setValue(lab + "Sessions", ++sessions);
	s->setValue(lab + "LastOpen", now);
	if (!s->containsKey(lab + "FirstUse")) s->setValue(lab + "FirstUse", now);
	const bool due = s->getValue("Answer").isEmpty() && now >= longValue(*s, "AskAgain") && sessions >= kFirstAsk
		&& now - longValue(*s, lab + "FirstUse") >= kFirstWait;
	if (due) s->setValue("AskAgain", now + kUnanswered);
	s->saveIfNeeded();
	return due ? sessions : 0;
}

void SupportAsk::answered(Answer _answer)
{
	auto s = settings();
	if (_answer == Answer::later)
		s->setValue("AskAgain", juce::Time::currentTimeMillis() + kLater);
	else
		s->setValue("Answer", _answer == Answer::never ? "never" : "supported");
	s->saveIfNeeded();
}
