#pragma once
// The editor as the HTML page in ui/index.html, shown in a JUCE 8 WebView. The two talk in events named "reverbatim".
// Page -> host, {type, ...}:
//   param {id, value 0..1} | plain {id, value in the parameter's own units} | text {id, text as typed} | gesture {id, begin}
//   loadIr | irData {name, data base64} | loadFit {name} | loadFactory {id} | fitAgain | cancel | listen {ir}
//   sample {on, which: 0 piano, 1 drums, 2 vocal; left out, the one before}
//   intro {act: play (its steps, on a demo) | yours (its last one, on the project) | close}
//   open {url}: a page in the system's browser, from About. Only https
//   openUpdate (the newer release's page in the system's browser) | skipUpdate (no reminder until the one after it)
//   support {answer: later | never | supported}: the support card answered (SupportAsk.h); supported opens Ko-fi
// Host -> page, {fn, args}, which calls window.reverbatim.<fn>(...args):
//   setParams, setParam, setFit, setStatus, setFitView, setFits, setDragging, setListen, setAgain, setSample, setIntroduction,
//   setVersion, setUpdate (version of a newer release, or "" for none), askSupport (sessions), setCpu (REVERBATIM_DEV)

#include <array>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include "PluginProcessor.h"
#include "UpdateCheck.h"

class ReverbatimWebEditor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
	explicit ReverbatimWebEditor(ReverbatimProcessor& _p);
	~ReverbatimWebEditor() override;

	void resized() override;
	void parentHierarchyChanged() override;	// on screen: a session, maybe the support card

	// On Linux the page runs in WebKitGTK in another process: drags reach the plugin window, never the page,
	// so the editor takes the drop. Elsewhere the WebView takes drops itself
	bool isInterestedInFileDrag(const juce::StringArray&) override { return true; }
	void fileDragEnter(const juce::StringArray&, int, int) override;
	void fileDragExit(const juce::StringArray&) override;
	void filesDropped(const juce::StringArray& _files, int, int) override;

	static bool isSupported();

private:
	struct Browser;

	static juce::WebBrowserComponent::Options options(ReverbatimWebEditor& _self);
	void call(const juce::String& _fn, const juce::Array<juce::var>& _args);

	// from the page
	void onUiEvent(const juce::var& _msg);
	void onValue(const juce::String& _type, const juce::var& _msg);
	void onGesture(const juce::var& _msg);
	void onIntroduction(const juce::String& _act);
	void chooseIr();

	// to the page: all of it, or thirty times a second whatever has changed since it was last told
	void pushAll();
	void timerCallback() override;
	void pushParams();
	void pushFit();
	void sendFit();
	void pushStatus();
	void pushView();
	void pushListen();
	void pushAgain();
	void pushSample();
	void pushFits();
	void pushUpdate();
	void pushSupport();

	// what the window shows and its controls move: the introduction's demo while there is one, or the project.
	// What is loaded or dropped always goes to the project
	ReverbatimProcessor& heard() const;
	ReverbatimProcessor& project();	// in the middle of the introduction: goes to its last step, which is about the project
	bool leaveDemo();
	void endGestures();

	ReverbatimProcessor& m_proc;
	const ReverbatimProcessor::AbUse m_abUse{ m_proc };
	std::unique_ptr<ReverbatimProcessor::AbUse> m_demoAbUse;
	std::unique_ptr<Browser> m_browser;
	bool m_loaded = false;
#if REVERBATIM_DEV
	CpuMeter::Reader m_cpu{ m_proc.cpu() };
	void pushCpu();
#endif

	// what the page was last told
	struct Sent
	{
		std::array<float, ReverbatimProcessor::NumParams> value;
		std::array<juce::String, ReverbatimProcessor::NumParams> text;
		int serial = -1;	// of the fit
		reverbatim::Controls controls;
		juce::String status, fits;
		int listen = -1;	// listening to the IR (bit 0), the IR there to listen to (bit 1)
		int again = -1;		// the fit can be made again
		int sample = -1;	// the sample is on (bit 0), the host runs audio (bit 1), and which one (from bit 2)
		int view = -1;		// serial of the running fit's view
		uint32_t update = ~0u;	// serial of the update check
#if REVERBATIM_DEV
		juce::String cpu;
#endif

		Sent() { value.fill(-1.0f); }
		// all but the parameters is told again at the next tick
		void forget()
		{
			serial = listen = again = sample = view = -1;
			update = ~0u;
			status.clear();
			fits.clear();
#if REVERBATIM_DEV
			cpu.clear();
#endif
		}
	};
	Sent m_sent;
	std::array<bool, ReverbatimProcessor::NumParams> m_dragging{};
	int m_fitsTicks = 0;
	juce::uint32 m_sampleBlocks = 0;
	int m_sampleStill = 0;	// ticks since it last went on

	std::unique_ptr<juce::FileChooser> m_chooser;
	juce::SharedResourcePointer<UpdateCheck> m_updates;	// one for all windows of this process
	bool m_counted = false;	// this window's session
	int m_supportAsk = 0;	// sessions, while the support card waits to be shown
	int m_supportWait = 0;	// ticks of the page loaded and nothing under way

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReverbatimWebEditor)
};
