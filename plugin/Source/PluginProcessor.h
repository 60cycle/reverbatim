#pragma once
// The plugin: a reverb fitted to the impulse response the user drops in.
// One worker thread fits IRs and builds designs (the network and the early kernels for the current controls);
// the audio thread only picks up finished designs, through an atomic pointer.

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "CpuMeter.h"
#include "Parameters.h"
#include "SamplePlayer.h"
#include "dsp/Output.h"
#include "dsp/Reverb.h"
#include "fit/Fit.h"
#include "fit/Model.h"

class ReverbatimProcessor : public juce::AudioProcessor, public ReverbatimParams, private juce::Thread
{
public:
	// Unreadable: the project has a fit this version cannot read. It stays in the project until another is chosen
	enum class State { Empty, Fitting, Ready, Failed, Unreadable };
	struct Status
	{
		State state = State::Empty;
		double progress = 0;
		juce::String text;
	};

	ReverbatimProcessor();
	~ReverbatimProcessor() override;

	void prepareToPlay(double _rate, int _block) override;
	void releaseResources() override {}
	bool isBusesLayoutSupported(const BusesLayout& _layouts) const override;
	void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

	juce::AudioProcessorEditor* createEditor() override;
	bool hasEditor() const override { return true; }

	const juce::String getName() const override { return "Reverbatim"; }
	bool acceptsMidi() const override { return false; }
	bool producesMidi() const override { return false; }
	double getTailLengthSeconds() const override { return m_tailSec.load(); }

	int getNumPrograms() override { return 1; }
	int getCurrentProgram() override { return 0; }
	void setCurrentProgram(int) override {}
	const juce::String getProgramName(int) override { return {}; }
	void changeProgramName(int, const juce::String&) override {}

	void getStateInformation(juce::MemoryBlock& _dest) override;
	void setStateInformation(const void* _data, int _size) override;

	juce::RangedAudioParameter* param(Param _p) const { return m_params[_p]; }

	// fitting, from the message thread: the result arrives later (status(), fitSerial())
	void fitFile(const juce::File& _file);
	void fitData(const juce::String& _name, const juce::MemoryBlock& _data);
	// an IR fitted before is not fitted again, unless by an older fitter
	bool loadSavedFit(const juce::String& _name);	// one from an older fitter plays at once, and is made again if its IR is here
	bool loadFactoryFit(const juce::String& _id);	// a space that comes with Reverbatim
	void cancelFit();	// back to what plays
	// A project keeps its fit as it is, also one from an older fitter: anything else would change a finished mix.
	// Making it again is for the user to ask, and possible where its IR is
	bool canFitAgain() const;
	void fitAgain();

	// A/B: hear the original IR (convolution) instead of the fitted reverb. Not saved: a session starts on the reverb
	void setListenToIr(bool _ir) { m_listenIr = _ir; }
	bool listeningToIr() const { return m_listenIr.load(); }
	bool irAvailable() const { return m_irReady.load(); }
	// The switch is in the window, so every editor holds an AbUse: while there is one, the IR runs beside the reverb
	// and has its tail when it is switched to. Without one it would cost more than the reverb, for nothing
	class AbUse
	{
	public:
		explicit AbUse(ReverbatimProcessor& _p) : m_count(_p.m_abUses) { ++m_count; }
		~AbUse() { --m_count; }

	private:
		std::atomic<int>& m_count;
		JUCE_DECLARE_NON_COPYABLE(AbUse)
	};

	SamplePlayer& sample() { return m_sample; }

	// The introduction plays on an instance of its own, laid over this one's output: Concert Hall, every control at its default.
	// Nothing done to it reaches the project or the host, and this one runs on underneath. From the message thread
	ReverbatimProcessor& startDemo();
	void endDemo();	// fades back to the project
	void dropDemo();	// at once, when the window closes
	ReverbatimProcessor* demo() const { return m_demoOn ? m_demo.get() : nullptr; }

#if REVERBATIM_DEV
	const CpuMeter& cpu() const { return m_cpu; }
#endif

	Status status() const;
	// the fit that runs, as far as it has got, for the picture of it; _serial goes up with every change
	reverbatim::FitView fitView(int& _serial) const;
	int fitSerial() const { return m_fitSerial.load(); }
	std::shared_ptr<const reverbatim::Fit> fit() const;
	// what a parameter plays as, in its own units: its default (as fitted) while its group is off
	double value(Param _p) const;
	reverbatim::Controls controls() const;
	reverbatim::OutputControls outputControls() const;

private:
	struct Job
	{
		juce::String name;
		juce::File file;
		juce::MemoryBlock data;
		std::shared_ptr<const reverbatim::Fit> again;	// instead of a file: the IR of this fit, from the library
		bool quiet = false;	// nobody asked for it: if it does not work out, what plays stays, without a word
		int request = 0;
	};

	void run() override;
	// The last thing asked for, by the user or the host: a job, or none (null) for a fit that is there already.
	// Whatever still runs for an earlier one gives way: it changes neither the fit nor the status any more
	void ask(std::unique_ptr<Job> _job, Status _status);
	static std::unique_ptr<Job> jobToMakeAgain(std::shared_ptr<const reverbatim::Fit> _fit, bool _quiet);	// from its IR in the library
	void doFit(const Job& _job);
	bool setFit(std::shared_ptr<const reverbatim::Fit> _fit, const Job* _from = nullptr);	// false: something else was asked for since that job
	void takeFit(reverbatim::Fit&& _fit);	// one made before: plays at once, and its IR follows
	void loadIr(const reverbatim::wav::Audio& _ir, const std::shared_ptr<const reverbatim::Fit>& _of);	// into the convolution, for A/B
	// builds a design for the current fit, controls and rate, and hands it to the audio thread
	void publishDesign();
	void retireDesigns(bool _all);
	void retireKept();	// with m_lock held: the designs kept so far go once the audio thread has let go of them
	void setStatus(State _s, double _p, const juce::String& _t);
	void processProject(juce::AudioBuffer<float>& _buf);
	// its steps, in this order
	bool pickUpDesign();	// false: nothing fitted yet
	void applyControls();
	bool switchIr();	// A/B: whether the IR runs beside the reverb in this block
	void playChunk(float* _l, float* _r, int _len, bool _irOn);
	void processDemo(juce::AudioBuffer<float>& _buf);
	void prepareDemo(ReverbatimProcessor& _demo) const;

	juce::AudioProcessorValueTreeState m_state;
	std::array<juce::RangedAudioParameter*, NumParams> m_params{};

	mutable std::mutex m_lock;	// from here to m_status, and m_designs
	std::shared_ptr<const reverbatim::Fit> m_fit;
	juce::String m_unread, m_unreadWhy;	// the project's fit as it was stored, while there is no other
	std::unique_ptr<Job> m_job;
	int m_request = 0;
	bool m_irWanted = false;	// the worker loads the IR of m_fit from the library
	Status m_status;
	reverbatim::FitView m_view;	// of the fit for m_request
	int m_viewSerial = 0;
	std::atomic<bool> m_cancel{ false };
	std::atomic<int> m_fitSerial{ 0 };

	// designs: kept alive here; the audio thread uses m_next and says so in m_inUse before it does
	struct Kept
	{
		std::shared_ptr<const reverbatim::Design> design;
		double retiredAtMs = 0;
	};
	std::vector<Kept> m_designs;
	std::atomic<const reverbatim::Design*> m_next{ nullptr };
	std::atomic<const reverbatim::Design*> m_inUse{ nullptr };
	reverbatim::Controls m_builtControls;
	int m_builtSerial = -1;
	double m_builtRate = 0;
	float m_wetGain = 1;	// of the fit and rate last built

	// audio thread
#if REVERBATIM_DEV
	CpuMeter m_cpu;
#endif
	reverbatim::Reverb m_reverb;
	reverbatim::OutputStage m_output;	// after the A/B: acts on both sides
	const reverbatim::Design* m_active = nullptr;
	std::vector<float> m_wetL, m_wetR;
	juce::SmoothedValue<float> m_mix;

	// A/B: the original IR, convolved (zero latency, non-uniform partitions), crossfaded with the reverb.
	// 1024: larger costs a little less on average, but more at once, every time one of its blocks is full
	juce::dsp::Convolution m_conv{ juce::dsp::Convolution::NonUniform{ 1024 } };
	std::atomic<bool> m_irReady{ false }, m_listenIr{ false };
	std::atomic<int> m_abUses{ 0 };
	bool m_irRuns = false;
	juce::SmoothedValue<float> m_ab;	// 0 the reverb, 1 the IR
	juce::AudioBuffer<float> m_irWet;
	reverbatim::PreDelay m_irPre;	// the Pre-delay control for the IR side
	std::atomic<double> m_rate{ 0 };
	std::atomic<double> m_onsetSec{ 0 };
	std::atomic<double> m_tailSec{ 0 };

	SamplePlayer m_sample;
	std::unique_ptr<ReverbatimProcessor> m_demo;	// changed under the callback lock, which every wrapper holds around processBlock
	std::atomic<bool> m_demoOn{ false };
	float m_demoGain = 0;
	juce::AudioBuffer<float> m_demoBuf;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReverbatimProcessor)
};
