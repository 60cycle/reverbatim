#pragma once
// The plain editor, for systems without a usable WebView: a button to load an IR, the fit's status,
// and JUCE's generic controls for the parameters.

#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

class ReverbatimEditor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
	explicit ReverbatimEditor(ReverbatimProcessor& _p);
	~ReverbatimEditor() override;

	void paint(juce::Graphics& _g) override;
	void resized() override;

	bool isInterestedInFileDrag(const juce::StringArray&) override { return true; }
	void filesDropped(const juce::StringArray& _files, int, int) override;

private:
	void timerCallback() override;

	ReverbatimProcessor& m_proc;
	const ReverbatimProcessor::AbUse m_abUse{ m_proc };
#if REVERBATIM_DEV
	CpuMeter::Reader m_cpu{ m_proc.cpu() };
#endif
	juce::TextButton m_load{ "Load IR..." };
	juce::Label m_status;
	juce::ToggleButton m_listenIr{ "Listen to the IR" };	// A/B
	juce::TextButton m_again{ "Fit again" };	// only there for a fit from an older fitter
	juce::GenericAudioProcessorEditor m_generic;
	std::unique_ptr<juce::FileChooser> m_chooser;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReverbatimEditor)
};
