#include "PluginEditor.h"

ReverbatimEditor::ReverbatimEditor(ReverbatimProcessor& _p) : AudioProcessorEditor(_p), m_proc(_p), m_generic(_p)
{
	addAndMakeVisible(m_load);
	addAndMakeVisible(m_status);
	addAndMakeVisible(m_listenIr);
	m_listenIr.onClick = [this] { m_proc.setListenToIr(m_listenIr.getToggleState()); };
	addChildComponent(m_again);
	m_again.setTooltip("An older Reverbatim made this fit. Measures its IR again, with the fitting of this version");
	m_again.onClick = [this] { m_proc.fitAgain(); };
	addAndMakeVisible(m_generic);
	m_load.onClick = [this]
	{
		m_chooser = std::make_unique<juce::FileChooser>("Load an impulse response", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg");
		m_chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this](const juce::FileChooser& _fc)
		{
			if (_fc.getResult() != juce::File()) m_proc.fitFile(_fc.getResult());
		});
	};
	setSize(520, 120 + m_generic.getHeight());
	startTimerHz(10);
}

ReverbatimEditor::~ReverbatimEditor() { stopTimer(); }

void ReverbatimEditor::paint(juce::Graphics& _g)
{
	_g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
}

void ReverbatimEditor::resized()
{
	auto r = getLocalBounds().reduced(10);
	auto top = r.removeFromTop(30);
	m_load.setBounds(top.removeFromLeft(110));
	top.removeFromLeft(10);
	m_listenIr.setBounds(top.removeFromRight(140));
	if (m_again.isVisible()) m_again.setBounds(top.removeFromRight(90));
	m_status.setBounds(top);
	r.removeFromTop(10);
	m_generic.setBounds(r);
}

void ReverbatimEditor::filesDropped(const juce::StringArray& _files, int, int)
{
	if (!_files.isEmpty()) m_proc.fitFile(juce::File(_files[0]));
}

void ReverbatimEditor::timerCallback()
{
	const auto s = m_proc.status();
	const auto f = m_proc.fit();
	juce::String text;
	switch (s.state)
	{
	case ReverbatimProcessor::State::Fitting: text = s.text + " (" + juce::String(juce::roundToInt(s.progress * 100)) + " %)"; break;
	case ReverbatimProcessor::State::Failed: text = s.text; break;
	case ReverbatimProcessor::State::Unreadable: text = "The fit of this project: " + s.text; break;
	default: text = f ? juce::String(f->name) : juce::String("Drop an impulse response here, or load one");
	}
#if REVERBATIM_DEV
	text << "   CPU " << m_cpu.text();
#endif
	if (m_status.getText() != text) m_status.setText(text, juce::dontSendNotification);
	if (const bool again = m_proc.canFitAgain(); again != m_again.isVisible())
	{
		m_again.setVisible(again);
		resized();
	}
	m_listenIr.setEnabled(m_proc.irAvailable());
	m_listenIr.setToggleState(m_proc.listeningToIr(), juce::dontSendNotification);
}
