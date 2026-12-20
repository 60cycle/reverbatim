#pragma once
// Asking for a coffee on Ko-fi once someone uses Reverbatim regularly: a card over the window (askSupport in ui/index.html),
// a note signed by its maker. Never early: from the 10th session, at least two days after the first, as the window opens.
// "Not now" asks again two weeks later; "Don't show this again", or the coffee, never again. Ko-fi also stays in About.
//
// A session: the editor on screen at least an hour after it last was. What it keeps is shared with every 60 Cycle plugin
// (PedalLab's labs, core/plugin/SupportAsk.cpp there): SupportAsk.settings in the 60 Cycle folder, the same keys and the
// same lock, so that an answer in one is the answer in all.

#include <juce_data_structures/juce_data_structures.h>

namespace SupportAsk
{
	inline constexpr const char* kKofi = "https://ko-fi.com/patrickiel";

	enum class Answer { later, never, supported };

	// The editor is on screen: counts a session; the sessions if it is time to ask, else 0. Asking holds off the next ask
	// a day, in case the window closes unanswered
	int opened();
	void answered(Answer _answer);

	// ~/.config/60 Cycle, ~/Library/Application Support/60 Cycle, %APPDATA%\60 Cycle: as PedalLab's makerFolder()
	juce::File folder();
}
