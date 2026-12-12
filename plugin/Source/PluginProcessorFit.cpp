// The processor's other half, off the audio thread: what is asked of it (a file to fit, a saved fit, a space),
// the worker that fits and builds designs, and how a finished design gets to the audio thread.
#include "PluginProcessor.h"

#include "FitLibrary.h"
#include "fit/Fit.h"

namespace
{
	std::mutex g_buildLock;	// one design build at a time (worker, prepareToPlay, offline processBlock), whatever the instance
}

std::shared_ptr<const reverbatim::Fit> ReverbatimProcessor::fit() const
{
	std::lock_guard<std::mutex> l(m_lock);
	return m_fit;
}

ReverbatimProcessor::Status ReverbatimProcessor::status() const
{
	std::lock_guard<std::mutex> l(m_lock);
	return m_status;
}

reverbatim::FitView ReverbatimProcessor::fitView(int& _serial) const
{
	std::lock_guard<std::mutex> l(m_lock);
	_serial = m_viewSerial;
	return m_view;
}

void ReverbatimProcessor::setStatus(State _s, double _p, const juce::String& _t)
{
	std::lock_guard<std::mutex> l(m_lock);
	m_status = { _s, _p, _t };
}

bool ReverbatimProcessor::setFit(std::shared_ptr<const reverbatim::Fit> _fit, const Job* _from)
{
	{
		std::lock_guard<std::mutex> l(m_lock);
		if (_from && _from->request != m_request) return false;
		m_irReady = false;	// the caller loads the IR that goes with it, if there is one
		m_fit = _fit;
		m_unread.clear();
		m_onsetSec = _fit ? _fit->onsetSec : 0.0;
		double longest = 0;
		if (_fit)
			for (double v : _fit->modelT60) longest = std::max(longest, v);
		m_tailSec = _fit ? _fit->onsetSec + longest * 8 + 0.25 : 0.0;	// up to Decay 4x, Low decay 2x
		++m_fitSerial;
	}
	if (!_fit)
	{
		// nothing to play: the audio thread lets the signal pass; the old design retires
		std::lock_guard<std::mutex> build(g_buildLock);
		std::lock_guard<std::mutex> l(m_lock);
		retireKept();
		m_next.store(nullptr);
		m_builtSerial = -1;
	}
	notify();
	return true;
}

void ReverbatimProcessor::loadIr(const reverbatim::wav::Audio& _ir, const std::shared_ptr<const reverbatim::Fit>& _of)
{
	if (_ir.channels.empty()) return;
	const int n = static_cast<int>(_ir.frames());
	juce::AudioBuffer<float> buf(2, n);
	for (int c = 0; c < 2; ++c)
	{
		const auto& src = _ir.channels[std::min<size_t>(static_cast<size_t>(c), _ir.channels.size() - 1)];
		buf.copyFrom(c, 0, src.data(), n);
	}
	// as recorded: its own pre-delay kept (no trim) and its own level (no normalising), like the fit
	m_conv.loadImpulseResponse(std::move(buf), _ir.rate, juce::dsp::Convolution::Stereo::yes,
		juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
	std::lock_guard<std::mutex> l(m_lock);
	if (m_fit == _of) m_irReady = true;	// another fit may have come meanwhile: this is not its IR
}

void ReverbatimProcessor::ask(std::unique_ptr<Job> _job, Status _status)
{
	{
		std::lock_guard<std::mutex> l(m_lock);
		++m_request;
		if (_job) _job->request = m_request;
		m_job = std::move(_job);
		m_status = std::move(_status);
		m_view = {};
		++m_viewSerial;
		m_cancel = true;	// a fit still running gives way
	}
	notify();
}

void ReverbatimProcessor::cancelFit()
{
	Status back;
	{
		std::lock_guard<std::mutex> l(m_lock);
		if (m_fit) back = { State::Ready, 1, {} };
		else if (m_unread.isNotEmpty()) back = { State::Unreadable, 0, m_unreadWhy };
	}
	ask(nullptr, std::move(back));
}

void ReverbatimProcessor::fitFile(const juce::File& _file)
{
	auto job = std::make_unique<Job>();
	job->name = _file.getFileNameWithoutExtension();
	job->file = _file;
	ask(std::move(job), { State::Fitting, 0.0, "reading " + _file.getFileName() });
}

void ReverbatimProcessor::fitData(const juce::String& _name, const juce::MemoryBlock& _data)
{
	auto job = std::make_unique<Job>();
	job->name = juce::File::createFileWithoutCheckingPath(_name).getFileNameWithoutExtension();
	job->data = _data;
	ask(std::move(job), { State::Fitting, 0.0, "reading " + _name });
}

std::unique_ptr<ReverbatimProcessor::Job> ReverbatimProcessor::jobToMakeAgain(std::shared_ptr<const reverbatim::Fit> _fit, bool _quiet)
{
	auto job = std::make_unique<Job>();
	job->name = _fit->name;
	job->again = std::move(_fit);
	job->quiet = _quiet;
	return job;
}

bool ReverbatimProcessor::canFitAgain() const
{
	std::lock_guard<std::mutex> l(m_lock);
	return m_fit && m_fit->fitter < reverbatim::kFitterVersion && m_irReady;
}

void ReverbatimProcessor::fitAgain()
{
	const auto f = fit();
	if (!f || !canFitAgain()) return;
	if (!f->factory.empty())
	{
		loadFactoryFit(f->factory);	// Reverbatim comes with it made by this fitter
		return;
	}
	ask(jobToMakeAgain(f, false), { State::Fitting, 0.0, "reading the IR" });
}

bool ReverbatimProcessor::loadSavedFit(const juce::String& _name)
{
	reverbatim::Fit f;
	if (const auto error = FitLibrary::load(_name, f); error.isNotEmpty())
	{
		setStatus(State::Failed, 0, _name + ": " + error);
		return false;
	}
	takeFit(std::move(f));
	// projects have their own copy, so making it again here changes none of them
	if (const auto now = fit(); now && now->fitter < reverbatim::kFitterVersion) ask(jobToMakeAgain(now, true), { State::Ready, 1, {} });
	return true;
}

bool ReverbatimProcessor::loadFactoryFit(const juce::String& _id)
{
	reverbatim::Fit f;
	if (!FitLibrary::loadFactory(_id, f))
	{
		setStatus(State::Failed, 0, "could not load the space " + _id);
		return false;
	}
	takeFit(std::move(f));
	return true;
}

void ReverbatimProcessor::takeFit(reverbatim::Fit&& _fit)
{
	ask(nullptr, { State::Ready, 1, {} });
	setFit(std::make_shared<reverbatim::Fit>(std::move(_fit)));
	{
		std::lock_guard<std::mutex> l(m_lock);
		m_irWanted = true;	// for A/B, when this computer has it
	}
	notify();
}

void ReverbatimProcessor::run()
{
	while (!threadShouldExit())
	{
		std::unique_ptr<Job> job;
		bool irWanted = false;
		{
			std::lock_guard<std::mutex> l(m_lock);
			job = std::move(m_job);
			if (job) m_cancel = false;	// here, not in doFit: whatever is asked for from now on cancels it
			std::swap(irWanted, m_irWanted);
		}
		if (m_rate.load() > 0) publishDesign();	// first: a fit that is about to be made again plays meanwhile
		if (irWanted)
		{
			reverbatim::wav::Audio ir;
			const auto f = fit();
			if (f && FitLibrary::loadIr(*f, ir)) loadIr(ir, f);
		}
		if (job)
		{
			doFit(*job);
			if (m_rate.load() > 0) publishDesign();
		}
		retireDesigns(false);
		wait(20);
	}
}

void ReverbatimProcessor::doFit(const Job& _job)
{
	auto say = [&](State _s, double _p, const juce::String& _t)
	{
		std::lock_guard<std::mutex> l(m_lock);
		if (_job.request == m_request) m_status = { _s, _p, _t };
	};
	auto fail = [&](const juce::String& _why)
	{
		if (_job.quiet) say(State::Ready, 1, {});
		else say(State::Failed, 0, _job.name + ": " + _why);
	};

	reverbatim::wav::Audio ir;
	juce::String err;
	if (_job.again) err = FitLibrary::loadIr(*_job.again, ir) ? juce::String() : juce::String("its IR is not on this computer");
	else if (_job.file != juce::File()) err = FitLibrary::readIr(_job.file, ir);
	else err = FitLibrary::readIr(std::make_unique<juce::MemoryInputStream>(_job.data, false), ir);
	if (err.isNotEmpty()) return fail(err);

	const auto place = FitLibrary::placeFor(_job.name, ir);
	reverbatim::Fit f;
	if (place.fit && place.fit->fitter >= reverbatim::kFitterVersion)
	{
		f = *place.fit;	// fitted before
		reverbatim::wav::Audio kept;
		if (!FitLibrary::loadIr(f, kept)) FitLibrary::saveIr(place.name, ir);
	}
	else
	{
		reverbatim::FitOptions o;
		o.cancel = &m_cancel;
		o.progress = [&](double _p, const std::string& _what) { say(State::Fitting, _p, _what); };
		o.view = [&](const reverbatim::FitView& _v)
		{
			std::lock_guard<std::mutex> l(m_lock);
			if (_job.request != m_request) return;
			m_view = _v;
			++m_viewSerial;
		};
		std::string e;
		if (!reverbatim::fitImpulseResponse(ir, f, e, o)) return fail(e);	// cancelled: something else was asked for, so this is not heard
		f.name = place.name.toStdString();
		FitLibrary::save(f);
		FitLibrary::saveIr(place.name, ir);
	}
	const auto made = std::make_shared<const reverbatim::Fit>(std::move(f));
	if (!setFit(made, &_job)) return;
	loadIr(ir, made);
	say(State::Ready, 1, {});
}

void ReverbatimProcessor::publishDesign()
{
	std::lock_guard<std::mutex> build(g_buildLock);
	const int serial = m_fitSerial.load();	// before the fit: one that comes in between is built at the next call, not missed
	const auto f = fit();
	const double rate = m_rate.load();
	const reverbatim::Controls c = controls();
	if (!f || rate <= 0 || (serial == m_builtSerial && rate == m_builtRate && c == m_builtControls)) return;

	if (serial != m_builtSerial || rate != m_builtRate) m_wetGain = static_cast<float>(reverbatim::wetGain(*f, rate));
	auto d = reverbatim::buildDesign(*f, c, rate);
	d->wetGain = m_wetGain;	// both sides of the A/B: the IR keeps its level against the fit
	{
		std::lock_guard<std::mutex> l(m_lock);
		retireKept();
		m_designs.push_back({ d, 0 });
	}
	m_next.store(d.get());
	m_builtSerial = serial;
	m_builtRate = rate;
	m_builtControls = c;

	m_tailSec = f->onsetSec + reverbatim::longestT60(f->fdn, c) + 0.25;
}

void ReverbatimProcessor::retireKept()
{
	const double now = juce::Time::getMillisecondCounterHiRes();
	for (auto& k : m_designs)
		if (k.retiredAtMs == 0) k.retiredAtMs = now;
}

void ReverbatimProcessor::retireDesigns(bool _all)
{
	std::lock_guard<std::mutex> l(m_lock);
	const double now = juce::Time::getMillisecondCounterHiRes();
	const auto* next = m_next.load();
	const auto* used = m_inUse.load();
	m_designs.erase(std::remove_if(m_designs.begin(), m_designs.end(), [&](const Kept& _k)
	{
		if (_all) return true;
		const auto* p = _k.design.get();
		// the audio thread reads m_next and marks it in use before it touches it: two seconds is ages
		return _k.retiredAtMs > 0 && p != next && p != used && now - _k.retiredAtMs > 2000;
	}), m_designs.end());
	if (_all)
	{
		m_next = nullptr;
		m_inUse = nullptr;
	}
}
