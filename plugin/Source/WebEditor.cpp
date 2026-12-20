#include "WebEditor.h"

#include "BinaryData.h"
#include "FitLibrary.h"
#include "SupportAsk.h"

#if JUCE_LINUX || JUCE_BSD
 #include <dlfcn.h>
#endif

namespace
{
	constexpr int g_w = 1080, g_h = 750;	// as #stage in ui/index.html

	std::vector<std::byte> pageBytes()
	{
		const auto* p = reinterpret_cast<const std::byte*>(BinaryData::index_html);
		return { p, p + BinaryData::index_htmlSize };
	}

	// On Windows JUCE only uses WebView2 when asked to, and WebView2 needs a writable data folder
	juce::WebBrowserComponent::Options baseOptions()
	{
		return juce::WebBrowserComponent::Options{}
#if JUCE_WINDOWS
			.withBackend(juce::WebBrowserComponent::Options::Backend::webview2)
			.withWinWebView2Options(juce::WebBrowserComponent::Options::WinWebView2{}
				.withUserDataFolder(FitLibrary::folder().getSiblingFile("WebView2")))
#endif
			.withNativeIntegrationEnabled();
	}

	juce::var floats(const reverbatim::BandArray& _a)
	{
		juce::Array<juce::var> out;
		for (double v : _a) out.add(v);
		return out;
	}
}

struct ReverbatimWebEditor::Browser : juce::WebBrowserComponent
{
	Browser(const Options& _o, std::function<void()> _onLoaded) : WebBrowserComponent(_o), onLoaded(std::move(_onLoaded)) {}
	void pageFinishedLoading(const juce::String&) override { if (onLoaded) onLoaded(); }
	std::function<void()> onLoaded;
};

juce::WebBrowserComponent::Options ReverbatimWebEditor::options(ReverbatimWebEditor& _self)
{
	return baseOptions()
		.withKeepPageLoadedWhenBrowserIsHidden()
		.withResourceProvider([](const juce::String& _path) -> std::optional<juce::WebBrowserComponent::Resource>
		{
			if (_path == "/" || _path == "/index.html") return juce::WebBrowserComponent::Resource{ pageBytes(), "text/html; charset=utf-8" };
			return std::nullopt;
		})
		.withEventListener("reverbatim", [&_self](const juce::var& _msg) { _self.onUiEvent(_msg); });
}

bool ReverbatimWebEditor::isSupported()
{
#if JUCE_LINUX || JUCE_BSD
	// JUCE says yes whether WebKitGTK is installed or not, then shows an empty window
	static const bool installed = []
	{
		for (const char* name : { "libwebkit2gtk-4.1.so.0", "libwebkit2gtk-4.0.so.37" })
			if (void* lib = dlopen(name, RTLD_LAZY | RTLD_LOCAL))
			{
				dlclose(lib);
				return true;
			}
		return false;
	}();
	if (!installed) return false;
#endif
	return juce::WebBrowserComponent::areOptionsSupported(baseOptions());
}

ReverbatimWebEditor::ReverbatimWebEditor(ReverbatimProcessor& _p) : AudioProcessorEditor(_p), m_proc(_p)
{
	m_browser = std::make_unique<Browser>(options(*this), [this]
	{
		m_loaded = true;
		pushAll();
		// the first time on this computer, unless there is a project to show
		if (!FitLibrary::introduced() && m_proc.status().state == ReverbatimProcessor::State::Empty) call("setIntroduction", { "welcome" });
	});
	addAndMakeVisible(*m_browser);
	setResizable(true, true);
	setResizeLimits(g_w * 4 / 5, g_h * 4 / 5,	/* smaller, and the text is hard to read */ g_w * 2, g_h * 2);
	setSize(g_w, g_h);
	m_browser->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
	m_updates->start();
	startTimerHz(30);
}

ReverbatimWebEditor::~ReverbatimWebEditor()
{
	stopTimer();
	endGestures();
	m_demoAbUse.reset();
	m_proc.dropDemo();
	m_proc.sample().setPlaying(false);
}

void ReverbatimWebEditor::parentHierarchyChanged()
{
	AudioProcessorEditor::parentHierarchyChanged();
	// counted once the host has put the window on screen: a test that makes the editor never does
	if (getPeer() == nullptr || std::exchange(m_counted, true)) return;
	m_supportAsk = SupportAsk::opened();
}

void ReverbatimWebEditor::endGestures()
{
	for (int i = 0; i < ReverbatimProcessor::NumParams; ++i)
		if (std::exchange(m_dragging[static_cast<size_t>(i)], false)) heard().param(static_cast<ReverbatimProcessor::Param>(i))->endChangeGesture();
}

ReverbatimProcessor& ReverbatimWebEditor::heard() const
{
	auto* demo = m_proc.demo();
	return demo ? *demo : m_proc;
}

bool ReverbatimWebEditor::leaveDemo()
{
	if (!m_proc.demo()) return false;
	endGestures();
	m_demoAbUse.reset();
	m_proc.endDemo();
	pushAll();
	return true;
}

ReverbatimProcessor& ReverbatimWebEditor::project()
{
	if (leaveDemo())
	{
		m_proc.sample().setPlaying(true);	// to hear what is chosen there
		call("setIntroduction", { "yours" });
	}
	return m_proc;
}

void ReverbatimWebEditor::resized()
{
	m_browser->setBounds(getLocalBounds());
}

void ReverbatimWebEditor::call(const juce::String& _fn, const juce::Array<juce::var>& _args)
{
	if (!m_loaded) return;
	auto* o = new juce::DynamicObject();
	o->setProperty("fn", _fn);
	o->setProperty("args", _args);
	m_browser->emitEventIfBrowserIsVisible("reverbatim", juce::var(o));
}

void ReverbatimWebEditor::onUiEvent(const juce::var& _msg)
{
	const auto type = _msg["type"].toString();
	// the controls: of what is heard
	if (type == "param" || type == "plain" || type == "text") onValue(type, _msg);
	else if (type == "gesture") onGesture(_msg);
	else if (type == "listen") heard().setListenToIr(static_cast<bool>(_msg["ir"]));
	else if (type == "sample")
	{
		auto& player = heard().sample();
		if (_msg.hasProperty("which")) player.choose(static_cast<int>(_msg["which"]));
		player.setPlaying(static_cast<bool>(_msg["on"]));
	}
	// what is loaded: into the project
	else if (type == "loadIr") chooseIr();
	else if (type == "irData")
	{
		juce::MemoryOutputStream mo;
		if (juce::Base64::convertFromBase64(mo, _msg["data"].toString())) project().fitData(_msg["name"].toString(), mo.getMemoryBlock());
	}
	else if (type == "loadFit") project().loadSavedFit(_msg["name"].toString());
	else if (type == "loadFactory") project().loadFactoryFit(_msg["id"].toString());
	else if (type == "fitAgain") m_proc.fitAgain();
	else if (type == "cancel") m_proc.cancelFit();
	else if (type == "intro") onIntroduction(_msg["act"].toString());
	else if (type == "open")
	{
		// the page asks for its own links, but a web page should never start anything else on this computer
		const auto url = _msg["url"].toString();
		if (url.startsWith("https://")) juce::URL(url).launchInDefaultBrowser();
	}
	else if (type == "openUpdate")
	{
		if (const auto r = m_updates->newer(); r.url.isNotEmpty()) juce::URL(r.url).launchInDefaultBrowser();
	}
	else if (type == "skipUpdate") m_updates->skip();
	else if (type == "support")
	{
		const auto answer = _msg["answer"].toString();
		if (answer == "supported") juce::URL(SupportAsk::kKofi).launchInDefaultBrowser();
		SupportAsk::answered(answer == "supported" ? SupportAsk::Answer::supported
			: answer == "never" ? SupportAsk::Answer::never : SupportAsk::Answer::later);
	}
}

namespace
{
	// which parameter a message is about, or -1
	int paramIndex(const juce::var& _msg)
	{
		const auto id = _msg["id"].toString();
		for (int i = 0; i < ReverbatimProcessor::NumParams; ++i)
			if (id == ReverbatimProcessor::ParamInfo[i].id) return i;
		return -1;
	}
}

// a value: 0 .. 1 from a knob, in the parameter's own units from the curve, or as someone typed it
void ReverbatimWebEditor::onValue(const juce::String& _type, const juce::var& _msg)
{
	const int i = paramIndex(_msg);
	if (i < 0) return;
	auto* p = heard().param(static_cast<ReverbatimProcessor::Param>(i));
	const auto given = static_cast<float>(static_cast<double>(_msg["value"]));
	const auto text = _msg["text"].toString();
	if (_type == "text" && !text.containsAnyOf("0123456789") && !text.containsIgnoreCase("off") && !text.containsIgnoreCase("mono")) return;
	const auto v = juce::jlimit(0.0f, 1.0f, _type == "param" ? given : _type == "plain" ? p->convertTo0to1(given) : p->getValueForText(text));
	const bool gesture = !m_dragging[static_cast<size_t>(i)];
	if (gesture) p->beginChangeGesture();
	p->setValueNotifyingHost(v);
	if (gesture) p->endChangeGesture();
}

void ReverbatimWebEditor::onGesture(const juce::var& _msg)
{
	const int i = paramIndex(_msg);
	if (i < 0) return;
	const bool begin = _msg["begin"];
	if (begin != m_dragging[static_cast<size_t>(i)])
	{
		m_dragging[static_cast<size_t>(i)] = begin;
		auto* p = heard().param(static_cast<ReverbatimProcessor::Param>(i));
		if (begin) p->beginChangeGesture();
		else p->endChangeGesture();
	}
}

void ReverbatimWebEditor::onIntroduction(const juce::String& _act)
{
	if (_act == "yours") project();
	else if (_act == "play")
	{
		FitLibrary::setIntroduced();
		endGestures();
		m_demoAbUse.reset();	// of one from before, which goes now
		m_proc.sample().setPlaying(false);
		m_demoAbUse = std::make_unique<ReverbatimProcessor::AbUse>(m_proc.startDemo());
		pushAll();
	}
	else if (_act == "close")
	{
		FitLibrary::setIntroduced();
		leaveDemo();
		m_proc.sample().setPlaying(false);
	}
}

void ReverbatimWebEditor::fileDragEnter(const juce::StringArray&, int, int) { call("setDragging", { true }); }
void ReverbatimWebEditor::fileDragExit(const juce::StringArray&) { call("setDragging", { false }); }

void ReverbatimWebEditor::filesDropped(const juce::StringArray& _files, int, int)
{
	call("setDragging", { false });
	if (!_files.isEmpty()) project().fitFile(juce::File(_files[0]));
}

void ReverbatimWebEditor::chooseIr()
{
	m_chooser = std::make_unique<juce::FileChooser>("Load an impulse response", juce::File(), "*.wav;*.wave;*.aif;*.aiff;*.flac;*.ogg");
	m_chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this](const juce::FileChooser& _fc)
	{
		if (_fc.getResult() != juce::File()) project().fitFile(_fc.getResult());
	});
}

void ReverbatimWebEditor::pushAll()
{
	if (!m_loaded) return;
	juce::Array<juce::var> list;
	for (int i = 0; i < ReverbatimProcessor::NumParams; ++i)
	{
		auto* p = heard().param(static_cast<ReverbatimProcessor::Param>(i));
		auto* o = new juce::DynamicObject();
		o->setProperty("id", ReverbatimProcessor::ParamInfo[i].id);
		o->setProperty("name", p->getName(32));
		o->setProperty("default", p->getDefaultValue());
		o->setProperty("value", p->getValue());
		o->setProperty("text", p->getCurrentValueAsText());
		list.add(juce::var(o));
		m_sent.value[static_cast<size_t>(i)] = p->getValue();
		m_sent.text[static_cast<size_t>(i)] = p->getCurrentValueAsText();
	}
	call("setVersion", { juce::String(JucePlugin_VersionString) });
	call("setParams", { juce::var(list) });	// a var: { list } alone would copy the array and spread it
	m_sent.forget();
	timerCallback();
}

void ReverbatimWebEditor::sendFit()
{
	const auto f = heard().fit();
	if (!f)
	{
		call("setFit", { juce::var() });
		return;
	}
	// the model's decay as the controls make it: the fitted model scaled the way the controls scale the design
	const reverbatim::Controls c = heard().controls();
	const auto scaled = reverbatim::effectiveT60(f->fdn, c);
	reverbatim::BandArray model{}, hz{};
	double worst = 0;
	juce::Array<juce::var> valid;
	for (int k = 0; k < reverbatim::kBands; ++k)
	{
		hz[k] = reverbatim::bandHz(k);
		model[k] = f->modelT60[k] * scaled[k] / std::max(1e-9, f->fdn.t60[k]);
		valid.add(f->valid[k]);
		if (f->valid[k] && f->targetT60[k] > 0) worst = std::max(worst, std::abs(f->modelT60[k] / f->targetT60[k] - 1));
	}
	auto* o = new juce::DynamicObject();
	o->setProperty("name", juce::String(f->name));
	o->setProperty("factory", juce::String(f->factory));
	o->setProperty("teMs", f->teSec * 1000);
	o->setProperty("predelayMs", f->onsetSec * 1000);
	o->setProperty("passes", f->iterations);
	o->setProperty("worstPct", worst * 100);
	o->setProperty("correlation", f->targetCorrelation);
	o->setProperty("hz", floats(hz));
	o->setProperty("target", floats(f->targetT60));
	o->setProperty("fitted", floats(f->modelT60));
	o->setProperty("model", floats(model));
	o->setProperty("valid", valid);
	o->setProperty("freeze", c.freeze);
	if (const auto& m = f->match; m.cells > 0)	// a fit from before the match was kept with it has none
	{
		auto* mo = new juce::DynamicObject();
		mo->setProperty("total", m.total());
		mo->setProperty("say", juce::String(reverbatim::Match::say(m.total())));
		mo->setProperty("furthest", juce::String(m.furthest()));
		mo->setProperty("tone", m.tone);
		mo->setProperty("toneDb", m.toneDb);
		mo->setProperty("handOver", m.handOver);
		mo->setProperty("stereo", m.stereo);
		mo->setProperty("density", m.density);
		mo->setProperty("ringing", m.ringing);
		o->setProperty("match", juce::var(mo));
	}
	call("setFit", { juce::var(o) });
}

void ReverbatimWebEditor::timerCallback()
{
	if (!m_loaded) return;
	pushParams();
	pushFit();
	pushStatus();
	pushView();
	pushListen();
	pushAgain();
	pushSample();
#if REVERBATIM_DEV
	pushCpu();
#endif
	pushFits();
	pushUpdate();
	pushSupport();
}

void ReverbatimWebEditor::pushParams()
{
	for (int i = 0; i < ReverbatimProcessor::NumParams; ++i)
	{
		auto* p = heard().param(static_cast<ReverbatimProcessor::Param>(i));
		const float v = p->getValue();
		const auto text = p->getCurrentValueAsText();
		if (std::abs(v - m_sent.value[static_cast<size_t>(i)]) > 1e-5f || text != m_sent.text[static_cast<size_t>(i)])
		{
			m_sent.value[static_cast<size_t>(i)] = v;
			m_sent.text[static_cast<size_t>(i)] = text;
			call("setParam", { ReverbatimProcessor::ParamInfo[i].id, v, text });
		}
	}
}

// another fit, or the same one with its controls moved
void ReverbatimWebEditor::pushFit()
{
	const auto c = heard().controls();
	if (heard().fitSerial() != m_sent.serial || !(c == m_sent.controls))
	{
		const bool newFit = heard().fitSerial() != m_sent.serial;
		m_sent.serial = heard().fitSerial();
		m_sent.controls = c;
		sendFit();
		if (newFit) m_fitsTicks = 0;
	}
}

void ReverbatimWebEditor::pushStatus()
{
	const auto s = heard().status();
	const juce::String state = s.state == ReverbatimProcessor::State::Fitting ? "fitting" : s.state == ReverbatimProcessor::State::Failed ? "failed"
		: s.state == ReverbatimProcessor::State::Ready ? "ready" : s.state == ReverbatimProcessor::State::Unreadable ? "unreadable" : "empty";
	const juce::String key = state + "|" + juce::String(s.progress, 2) + "|" + s.text;
	if (key != m_sent.status)
	{
		m_sent.status = key;
		call("setStatus", { state, s.progress, s.text });
	}
}

// the fit that runs, as far as it has got: the IR's decay per octave, and every network tried with its own (setFitView in
// ui/index.html). Null before there is anything to show
void ReverbatimWebEditor::pushView()
{
	int serial = 0;
	const auto v = heard().fitView(serial);
	if (serial == m_sent.view) return;
	m_sent.view = serial;
	if (v.searches.empty())
	{
		call("setFitView", { juce::var() });
		return;
	}
	juce::Array<juce::var> valid, searches;
	for (bool b : v.valid) valid.add(b);
	for (const auto& s : v.searches)
	{
		auto* so = new juce::DynamicObject();
		so->setProperty("id", s.id);
		so->setProperty("passes", s.passes);
		so->setProperty("t60", floats(s.t60));
		so->setProperty("score", s.score);
		so->setProperty("in", s.in);
		searches.add(juce::var(so));
	}
	auto* o = new juce::DynamicObject();
	o->setProperty("target", floats(v.target));
	o->setProperty("valid", valid);
	o->setProperty("searches", searches);
	call("setFitView", { juce::var(o) });
}

void ReverbatimWebEditor::pushListen()
{
	const int listen = (heard().listeningToIr() ? 1 : 0) | (heard().irAvailable() ? 2 : 0);
	if (listen != m_sent.listen)
	{
		m_sent.listen = listen;
		call("setListen", { (listen & 1) != 0, (listen & 2) != 0 });
	}
}

void ReverbatimWebEditor::pushAgain()
{
	const int again = heard().canFitAgain() ? 1 : 0;
	if (again != m_sent.again)
	{
		m_sent.again = again;
		call("setAgain", { again != 0 });
	}
}

void ReverbatimWebEditor::pushSample()
{
	// some hosts run no audio while they are stopped, none does while Reverbatim is bypassed: half a second of it, and the page says so
	const auto& player = heard().sample();
	m_sampleStill = player.playing() && player.blocks() == m_sampleBlocks ? m_sampleStill + 1 : 0;
	m_sampleBlocks = player.blocks();
	const int sample = (player.playing() ? 1 : 0) | (m_sampleStill < 15 ? 2 : 0) | player.chosen() << 2;
	if (sample != m_sent.sample)
	{
		m_sent.sample = sample;
		call("setSample", { (sample & 1) != 0, (sample & 2) != 0, player.chosen() });
	}
}

#if REVERBATIM_DEV
void ReverbatimWebEditor::pushCpu()
{
	if (const auto& cpu = m_cpu.text(); cpu != m_sent.cpu)
	{
		m_sent.cpu = cpu;
		call("setCpu", { cpu });
	}
}
#endif

// the spaces Reverbatim comes with, and the saved fits: another instance may add one, so once a second
void ReverbatimWebEditor::pushFits()
{
	if (m_fitsTicks-- > 0) return;
	m_fitsTicks = 30;
	const auto names = FitLibrary::names();
	const auto joined = "fits\n" + names.joinIntoString("\n");	// never empty: the page gets the spaces without a saved fit too
	if (joined == m_sent.fits) return;
	m_sent.fits = joined;
	juce::Array<juce::var> list;
	for (const auto& n : names) list.add(n);
	juce::Array<juce::var> spaces;
	for (const auto& s : FitLibrary::factory())
	{
		auto* o = new juce::DynamicObject();
		o->setProperty("id", s.id);
		o->setProperty("name", s.name);
		o->setProperty("place", juce::String::fromUTF8(s.place));
		o->setProperty("credit", juce::String::fromUTF8(s.credit));
		spaces.add(juce::var(o));
	}
	call("setFits", { juce::var(list), juce::var(spaces) });
}

// a newer release, found by the update check: the bar offers it
void ReverbatimWebEditor::pushUpdate()
{
	const auto serial = m_updates->serial();
	if (serial == m_sent.update) return;
	m_sent.update = serial;
	call("setUpdate", { m_updates->newer().version });
}

// the support card, when it is time: a moment after the window opens, never over the introduction or a fit. The page
// shows it unless the introduction or About is open; left unanswered, SupportAsk asks again a day later
void ReverbatimWebEditor::pushSupport()
{
	if (m_supportAsk == 0) return;
	const bool busy = m_proc.demo() != nullptr || m_proc.status().state == ReverbatimProcessor::State::Fitting;
	m_supportWait = busy ? 0 : m_supportWait + 1;
	if (m_supportWait < 21) return;	// 0.7 s
	call("askSupport", { std::exchange(m_supportAsk, 0) });
}
