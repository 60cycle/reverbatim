#include "PluginProcessor.h"

#include "FitLibrary.h"
#include "PluginEditor.h"
#include "WebEditor.h"

ReverbatimProcessor::ReverbatimProcessor()
	: AudioProcessor(BusesProperties()
		.withInput("Input", juce::AudioChannelSet::stereo(), true)
		.withOutput("Output", juce::AudioChannelSet::stereo(), true)),
	  Thread("Reverbatim worker"),
	  m_state(*this, nullptr, "reverbatim", layout())	// projects are saved under this name: it stays
{
	for (int i = 0; i < NumParams; ++i) m_params[static_cast<size_t>(i)] = m_state.getParameter(ParamInfo[i].id);
	startThread(juce::Thread::Priority::low);
}

ReverbatimProcessor::~ReverbatimProcessor()
{
	ask(nullptr, {});
	stopThread(10000);
	m_reverb.setDesign(nullptr);
	retireDesigns(true);
}

bool ReverbatimProcessor::isBusesLayoutSupported(const BusesLayout& _layouts) const
{
	const auto in = _layouts.getMainInputChannelSet(), out = _layouts.getMainOutputChannelSet();
	return out == juce::AudioChannelSet::stereo() && (in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
}

double ReverbatimProcessor::value(Param _p) const
{
	const Param group = ParamInfo[_p].group;
	const auto* p = m_params[_p];
	const bool on = group == NumParams || m_params[group]->getValue() >= 0.5f;
	return p->convertFrom0to1(on ? p->getValue() : p->getDefaultValue());
}

reverbatim::Controls ReverbatimProcessor::controls() const
{
	reverbatim::Controls c;
	c.size = value(Size);
	c.decay = value(Decay);
	c.lowDecay = value(LowDecay);
	c.damping = value(Damping) / 100.0;
	c.modDepthMs = value(ModDepth);
	c.modRateHz = value(ModRate);
	const float shimmer = static_cast<float>(value(Shimmer));
	c.shimmer = percentIsOff(shimmer) ? 0 : shimmer / 100.0;
	c.freeze = m_params[Freeze]->getValue() >= 0.5f;
	return c;
}

reverbatim::OutputControls ReverbatimProcessor::outputControls() const
{
	const float low = static_cast<float>(value(LowCut)), high = static_cast<float>(value(HighCut)), duck = static_cast<float>(value(Duck));
	reverbatim::OutputControls c;
	c.lowCutHz = lowCutIsOff(low) ? 0 : low;
	c.highCutHz = highCutIsOff(high) ? 0 : high;
	c.width = value(Width) / 100.0;
	c.duckDb = duckIsOff(duck) ? 0 : duck;
	c.duckReleaseSec = value(DuckRelease) / 1000.0;
	return c;
}

void ReverbatimProcessor::prepareToPlay(double _rate, int _block)
{
	m_rate = _rate;
	m_reverb.prepare(_rate);
	m_output.set(outputControls());
	m_output.prepare(_rate);
	// the blocks the convolution is made for: it does a whole one's transforms however little of it a call brings,
	// so no larger than the host's, nor than 256 for a host that asks for more than it sends
	m_wetL.assign(static_cast<size_t>(std::clamp(_block, 32, 256)), 0.0f);
	m_wetR.assign(m_wetL.size(), 0.0f);
	m_mix.reset(_rate, 0.05);
	m_mix.setCurrentAndTargetValue(static_cast<float>(value(Mix)) / 100.0f);

	m_conv.prepare({ _rate, static_cast<juce::uint32>(m_wetL.size()), 2 });
	m_conv.reset();
	m_irWet.setSize(2, static_cast<int>(m_wetL.size()));
	m_ab.reset(_rate, 0.03);
	m_ab.setCurrentAndTargetValue(m_listenIr && m_irReady ? 1.0f : 0.0f);
	m_irPre.prepare(_rate, 0.3);
	m_irRuns = false;
	m_sample.prepare(_rate);
	{
		const juce::ScopedLock sl(getCallbackLock());
		m_demoBuf.setSize(2, static_cast<int>(m_wetL.size()));
		if (m_demo) prepareDemo(*m_demo);
	}

	// a design for this rate before the first block, set while the audio is stopped
	publishDesign();
	m_active = m_next.load();
	if (m_active && m_active->rate != _rate) m_active = nullptr;
	m_inUse = m_active;
	m_reverb.setDesign(m_active);
	m_reverb.reset();
}

void ReverbatimProcessor::processBlock(juce::AudioBuffer<float>& _buf, juce::MidiBuffer&)
{
	juce::ScopedNoDenormals noDenormals;
#if REVERBATIM_DEV
	const CpuMeter::Scope cpu(m_cpu, _buf.getNumSamples() / getSampleRate());
#endif
	processProject(_buf);
	if (m_demo && !isNonRealtime()) processDemo(_buf);
}

ReverbatimProcessor& ReverbatimProcessor::startDemo()
{
	auto d = std::make_unique<ReverbatimProcessor>();
	d->loadFactoryFit("concert_hall");
	if (m_rate.load() > 0) prepareDemo(*d);	// with its design built: the first note has its reverb
	d->m_sample.setPlaying(true);
	{
		const juce::ScopedLock sl(getCallbackLock());
		m_demo.swap(d);
		m_demoGain = 0;
		m_demoOn = true;
	}
	return *m_demo;	// one from before goes here, outside the lock
}

void ReverbatimProcessor::endDemo()
{
	m_demoOn = false;
	if (m_demo) m_demo->m_sample.setPlaying(false);
}

void ReverbatimProcessor::dropDemo()
{
	std::unique_ptr<ReverbatimProcessor> d;
	const juce::ScopedLock sl(getCallbackLock());
	m_demo.swap(d);
	m_demoOn = false;
}

void ReverbatimProcessor::prepareDemo(ReverbatimProcessor& _demo) const
{
	const int block = static_cast<int>(m_wetL.size());
	_demo.setPlayConfigDetails(2, 2, m_rate.load(), block);
	_demo.prepareToPlay(m_rate.load(), block);
}

void ReverbatimProcessor::processDemo(juce::AudioBuffer<float>& _buf)
{
	const bool on = m_demoOn.load();
	if (!on && m_demoGain <= 0) return;
	const float step = static_cast<float>((on ? 1 / 0.02 : -1 / 0.2) / getSampleRate());	// in before its first note, out with its tail
	juce::MidiBuffer none;
	for (int off = 0; off < _buf.getNumSamples(); off += m_demoBuf.getNumSamples())
	{
		const int len = std::min(m_demoBuf.getNumSamples(), _buf.getNumSamples() - off);
		juce::AudioBuffer<float> part(m_demoBuf.getArrayOfWritePointers(), 2, len);
		part.clear();
		m_demo->processBlock(part, none);
		float* const out[2] = { _buf.getWritePointer(0, off), _buf.getWritePointer(1, off) };
		for (int i = 0; i < len; ++i)
		{
			m_demoGain = std::clamp(m_demoGain + step, 0.0f, 1.0f);
			for (int c = 0; c < 2; ++c) out[c][i] = (1 - m_demoGain) * out[c][i] + m_demoGain * part.getSample(c, i);
		}
	}
}

void ReverbatimProcessor::processProject(juce::AudioBuffer<float>& _buf)
{
	const int n = _buf.getNumSamples();
	const int ins = getTotalNumInputChannels();
	if (ins == 1 && _buf.getNumChannels() > 1) _buf.copyFrom(1, 0, _buf, 0, 0, n);	// mono in: both sides

	if (isNonRealtime()) publishDesign();	// offline: automation on time (it returns at once when nothing changed)
	else m_sample.process(_buf.getWritePointer(0), _buf.getWritePointer(1), n);

	if (!pickUpDesign()) return;	// the signal passes as it is
	applyControls();
	const bool irOn = switchIr();

	float* l = _buf.getWritePointer(0);
	float* r = _buf.getWritePointer(1);
	const int chunk = static_cast<int>(m_wetL.size());
	for (int off = 0; off < n; off += chunk) playChunk(l + off, r + off, std::min(chunk, n - off), irOn);
}

bool ReverbatimProcessor::pickUpDesign()
{
	const reverbatim::Design* d = m_next.load();
	m_inUse.store(d);
	if (d && d->rate != m_reverb.rate()) d = m_active;
	if (d != m_active)
	{
		m_reverb.setDesign(d);
		m_active = d;
	}
	if (!m_active) return false;
	if (isNonRealtime() && m_sample.takeInside())
	{
		// a host may go offline without stopping the audio first: nothing of the sample gets into the render
		m_reverb.reset();
		m_output.reset();
		m_irRuns = false;
	}
	return true;
}

void ReverbatimProcessor::applyControls()
{
	const double predelaySec = value(Predelay) / 1000.0;
	m_reverb.setPredelay(m_onsetSec.load() + predelaySec);
	m_reverb.setLevels(dbToGain(static_cast<float>(value(Early))), dbToGain(static_cast<float>(value(Late))));
	const float shorten = static_cast<float>(value(DuckShorten));
	m_reverb.setShorten(percentIsOff(shorten) ? 0 : shorten / 100.0, value(DuckRelease) / 1000.0);
	m_output.set(outputControls());
	m_mix.setTargetValue(static_cast<float>(value(Mix)) / 100.0f);
	m_irPre.set(predelaySec);	// its own onset is in the IR, so only the Pre-delay control is added
}

bool ReverbatimProcessor::switchIr()
{
	// the IR runs while it is heard, or could be at any moment
	const bool irReady = m_irReady.load();
	m_ab.setTargetValue(irReady && m_listenIr.load() ? 1.0f : 0.0f);
	const bool irOn = irReady && (m_abUses.load() > 0 || m_ab.isSmoothing() || m_ab.getCurrentValue() > 0);
	if (irOn && !m_irRuns)
	{
		// from silence: what it still holds is from when it last ran
		m_conv.reset();
		m_irPre.reset();
	}
	m_irRuns = irOn;
	return irOn;
}

// the reverb, beside it the IR, the one faded into the other, then what acts on both, and the mix
void ReverbatimProcessor::playChunk(float* _l, float* _r, int _len, bool _irOn)
{
	m_reverb.process(_l, _r, m_wetL.data(), m_wetR.data(), static_cast<size_t>(_len));
	float* il = m_irWet.getWritePointer(0);
	float* ir = m_irWet.getWritePointer(1);
	if (_irOn)
	{
		// mono in, like the reverb
		m_irPre.process(_l, _r, il, static_cast<size_t>(_len));
		std::copy_n(il, _len, ir);
		auto block = juce::dsp::AudioBlock<float>(m_irWet).getSubBlock(0, static_cast<size_t>(_len));
		m_conv.process(juce::dsp::ProcessContextReplacing<float>(block));
	}
	else
	{
		std::fill(il, il + _len, 0.0f);
		std::fill(ir, ir + _len, 0.0f);
	}
	float* wl = m_wetL.data();
	float* wr = m_wetR.data();
	for (int i = 0; i < _len; ++i)
	{
		const float a = m_ab.getNextValue();
		wl[i] = (1 - a) * wl[i] + a * il[i];
		wr[i] = (1 - a) * wr[i] + a * ir[i];
	}
	m_output.process(_l, _r, wl, wr, static_cast<size_t>(_len));
	float dry, wet;
	reverbatim::mixGains(m_mix.getCurrentValue(), dry, wet);
	for (int i = 0; i < _len; ++i)
	{
		if (m_mix.isSmoothing()) reverbatim::mixGains(m_mix.getNextValue(), dry, wet);
		const float w = wet * m_active->wetGain;
		_l[i] = dry * _l[i] + w * wl[i];
		_r[i] = dry * _r[i] + w * wr[i];
	}
}

void ReverbatimProcessor::getStateInformation(juce::MemoryBlock& _dest)
{
	auto st = m_state.copyState();
	if (const auto f = fit()) st.setProperty("fit", juce::String(reverbatim::json::stringify(reverbatim::toJson(*f), -1)), nullptr);
	else
	{
		std::lock_guard<std::mutex> l(m_lock);
		if (m_unread.isNotEmpty()) st.setProperty("fit", m_unread, nullptr);	// for a Reverbatim that can read it
		else st.removeProperty("fit", nullptr);
	}
	if (const auto xml = st.createXml()) copyXmlToBinary(*xml, _dest);
}

void ReverbatimProcessor::setStateInformation(const void* _data, int _size)
{
	const auto xml = getXmlFromBinary(_data, _size);
	if (!xml || !xml->hasTagName(m_state.state.getType())) return;
	auto st = juce::ValueTree::fromXml(*xml);
	const juce::String text = st.getProperty("fit").toString();
	st.removeProperty("fit", nullptr);
	m_state.replaceState(st);

	reverbatim::Fit f;
	const juce::String error = text.isEmpty() ? juce::String() : FitLibrary::parse(text, f);
	if (text.isNotEmpty() && error.isEmpty()) takeFit(std::move(f));
	else
	{
		ask(nullptr, { text.isEmpty() ? State::Empty : State::Unreadable, 0, error });
		setFit(nullptr);
		std::lock_guard<std::mutex> l(m_lock);
		m_unread = text;
		m_unreadWhy = error;
	}
	if (m_rate.load() > 0) publishDesign();	// ready for an offline render that starts right away
}

juce::AudioProcessorEditor* ReverbatimProcessor::createEditor()
{
	if (ReverbatimWebEditor::isSupported()) return new ReverbatimWebEditor(*this);
	return new ReverbatimEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
	return new ReverbatimProcessor();
}
