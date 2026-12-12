// reverbatim-tune: the fitter improves itself. It fits every IR it is given, measures how close each fit comes (fit/Match.h),
// changes the fitter's constants (fit/Tuning.inc), and keeps a change that brings the fits closer.
// The IRs are dealt into three groups, so that what is kept is better and not just better here:
//   learn  a change must bring these closer
//   gate   and these as well, in no folder further away; over both groups by twice the standard error,
//          as the best of several changes always looks good where it was picked
//   exam   has no say in what is kept on the way. At the end it is measured once, with the old constants and the new: if it is
//          not closer, what was learnt holds for the other two groups only, and nothing is written
// While it looks, every IR is fitted with a few networks, one at a time, and their mean counts: with one, or with the best of
// several as in a real fit, the luck of the draw is larger than what a constant does. The tables show real fits
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <locale>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <io.h>
#define isatty _isatty
#define fileno _fileno
#else
#include <unistd.h>
#endif

#include "../dsp/Reverb.h"
#include "../fit/Fit.h"
#include "../fit/Report.h"
#include "Synth.h"

using namespace reverbatim;
namespace fs = std::filesystem;

namespace
{
	enum Group { Learn, Gate, Exam, kGroups };
	const char* const kGroupNames[] = { "learn", "gate", "exam" };
	constexpr Group kDeal[] = { Learn, Gate, Learn, Exam, Learn, Gate };

	// How one room came out
	struct Result
	{
		bool ok = false;
		Match match;
		double handSec = 0, earlySec = 0, fitSec = 0;	// earlySec: the hand-over, and as much of the bridge as it is loud
		double log = 3;		// of the match: what is compared. A room without a fit counts as 20 times a second take
		double loss() const { return log; }
	};

	struct Room
	{
		std::string name, folder;
		wav::Audio ir;
		Group group = Learn;
		std::unique_ptr<Reference> reference;	// from the hand-over of the first fit on, whatever later ones do with theirs
	};

	// _network: the one to fit, without a choice; < 0: as a fit is made
	// how close a fit comes to its IR, once the IR's yardstick is there
	void score(const Room& _room, const Fit& _f, Result& _r)
	{
		const auto design = buildDesign(_f, Controls{}, _room.ir.rate);
		_r.match = _room.reference->compare(renderImpulse(*design, _f.onsetSec, _room.ir.frames())).match;
		_r.ok = _r.match.cells > 0;
		if (_r.ok) _r.log = std::log(std::max(_r.match.total(), 0.05));
	}

	// _keep: the fit as well, to be scored later
	Result play(const Room& _room, const Tuning& _tuning, int _network = -1, Fit* _keep = nullptr)
	{
		Result r;
		Fit f;
		std::string error;
		FitOptions o;
		o.tuning = _tuning;
		if (_network >= 0)
		{
			o.tuning.starts = 1;
			o.firstStart = _network;
		}
		const auto t0 = std::chrono::steady_clock::now();
		if (!fitImpulseResponse(_room.ir, f, error, o)) return r;
		r.fitSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		r.handSec = f.teSec;
		for (double g : f.bridge) r.earlySec += g * g * kBridgeStepSec;
		r.earlySec += f.teSec;
		if (_keep) *_keep = f;
		if (!_room.reference) { r.ok = true; return r; }
		score(_room, f, r);
		return r;
	}

	// what it is doing, for the line that says how far it is. Only on a terminal, and on stderr: a log or a table piped
	// on stays as it was
	std::string g_doing = "fitting the IRs";
	const bool g_showProgress = isatty(fileno(stderr)) != 0;

	std::string clock(double _sec)
	{
		const int s = static_cast<int>(std::lround(std::max(0.0, _sec)));
		char b[32];
		std::snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60);
		return b;
	}

	template <typename Fn> void parallel(size_t _n, int _jobs, Fn _fn)
	{
		std::atomic<size_t> next{ 0 }, done{ 0 };
		std::vector<std::thread> threads;
		for (int j = 0; j < _jobs; ++j)
			threads.emplace_back([&] { for (size_t i; (i = next++) < _n;) { _fn(i); ++done; } });
		const auto start = std::chrono::steady_clock::now();
		while (g_showProgress && done < _n)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(250));
			const size_t d = done;
			const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
			std::fprintf(stderr, "\r\033[K%s: %zu of %zu, %s%s", g_doing.c_str(), d, _n, clock(sec).c_str(),
						 d ? (", " + clock(sec * static_cast<double>(_n - d) / static_cast<double>(d)) + " to go").c_str() : "");
		}
		for (auto& t : threads) t.join();
		if (g_showProgress) std::fprintf(stderr, "\r\033[K");
	}

	using Results = std::vector<Result>;	// one per room; those of a group not asked for are not ok

	std::vector<Results> measure(const std::vector<Room>& _rooms, const std::vector<Tuning>& _tunings, const std::set<Group>& _groups, int _jobs, int _networks = 0)
	{
		const size_t each = static_cast<size_t>(std::max(1, _networks));
		std::vector<Results> out(_tunings.size(), Results(_rooms.size()));
		struct Work { size_t tuning, room; };
		std::vector<Work> work;
		for (size_t i = 0; i < _rooms.size(); ++i)
			for (size_t t = 0; t < _tunings.size(); ++t)
				if (_groups.count(_rooms[i].group)) work.push_back({ t, i });
		std::vector<Result> played(work.size() * each);
		parallel(played.size(), _jobs, [&](size_t _i)
		{
			const Work& w = work[_i / each];
			played[_i] = play(_rooms[w.room], _tunings[w.tuning], _networks > 0 ? static_cast<int>(_i % each) : -1);
		});
		for (size_t i = 0; i < work.size(); ++i)
		{
			Result r = played[i * each];
			for (size_t j = 1; j < each; ++j)
			{
				r.log += played[i * each + j].log;
				r.earlySec += played[i * each + j].earlySec;
			}
			r.log /= static_cast<double>(each);
			r.earlySec /= static_cast<double>(each);
			out[work[i].tuning][work[i].room] = r;
		}
		return out;
	}

	// How much closer _b is than _a over the rooms of a group (and a folder): the mean of the log ratio, and how sure that is
	struct Gain
	{
		double mean = 0, error = 0;
		int n = 0;
	};
	Gain gain(const std::vector<Room>& _rooms, const Results& _a, const Results& _b, const std::set<Group>& _g, const std::string& _folder = {})
	{
		Gain r;
		double s = 0, s2 = 0;
		for (size_t i = 0; i < _rooms.size(); ++i)
		{
			if (!_g.count(_rooms[i].group) || (!_folder.empty() && _rooms[i].folder != _folder)) continue;
			const double d = _a[i].loss() - _b[i].loss();
			s += d;
			s2 += d * d;
			++r.n;
		}
		if (!r.n) return r;
		r.mean = s / r.n;
		r.error = r.n > 1 ? std::sqrt(std::max(0.0, s2 / r.n - r.mean * r.mean) / (r.n - 1)) : 0;
		return r;
	}

	double meanEarly(const std::vector<Room>& _rooms, const Results& _r, Group _g)
	{
		double s = 0;
		int n = 0;
		for (size_t i = 0; i < _rooms.size(); ++i)
			if (_rooms[i].group == _g) { s += _r[i].earlySec; ++n; }
		return n ? s / n : 0;
	}

	void line(const std::string& _name, const std::vector<const Result*>& _r)
	{
		Match m;
		double log = 0, hand = 0, sec = 0;
		int n = 0;
		for (const Result* r : _r)
		{
			if (!r->ok) continue;
			m.tone += r->match.tone; m.toneDb += r->match.toneDb; m.handOver += r->match.handOver; m.stereo += r->match.stereo;
			m.density += r->match.density; m.ringing += r->match.ringing;
			log += r->loss(); hand += r->earlySec; sec += r->fitSec;
			++n;
		}
		if (!n) { std::printf("%-34s no fit\n", _name.c_str()); return; }
		std::printf("%-34s %6.2f %6.2f %6.2f %9.2f %7.2f %8.2f %8.2f %9.0f %7.1f\n", _name.substr(0, 34).c_str(), std::exp(log / n), m.tone / n, m.toneDb / n, m.handOver / n, m.stereo / n, m.density / n, m.ringing / n, 1000 * hand / n, sec / n);
	}

	// _groups: a line for each group as well, which say something only while it looks for better constants
	void table(const std::vector<Room>& _rooms, const Results& _r, bool _each, bool _groups)
	{
		std::printf("%-34s %6s %6s %6s %9s %7s %8s %8s %9s %7s\n", "1 = as close as a second recording", "match", "tone", "(dB)", "hand-over", "stereo", "density", "ringing", "early ms", "fit s");
		std::set<std::string> folders;
		for (const Room& r : _rooms) folders.insert(r.folder);
		auto pick = [&](auto _want)
		{
			std::vector<const Result*> v;
			for (size_t i = 0; i < _rooms.size(); ++i)
				if (_want(_rooms[i])) v.push_back(&_r[i]);
			return v;
		};
		if (_each)
			for (size_t i = 0; i < _rooms.size(); ++i) line((_groups ? std::string(kGroupNames[_rooms[i].group]) + " " : std::string()) + _rooms[i].name, { &_r[i] });
		for (int g = 0; g < kGroups && _groups; ++g) line(std::string("= ") + kGroupNames[g], pick([&](const Room& _x) { return _x.group == g; }));
		for (const auto& f : folders) line("= " + fs::path(f).filename().string(), pick([&](const Room& _x) { return _x.folder == f; }));
		line("= all", pick([](const Room&) { return true; }));
	}

	std::string number(double _v)
	{
		std::ostringstream o;
		o.imbue(std::locale::classic());
		o.precision(4);
		o << _v;
		return o.str();
	}

	std::string differences(const Tuning& _from, const Tuning& _to)
	{
		std::string s;
		for (const auto& f : kTuningFields)
			if (_from.*f.value != _to.*f.value) s += std::string(s.empty() ? "" : ", ") + f.name + " " + number(_from.*f.value) + " -> " + number(_to.*f.value);
		return s.empty() ? "no change" : s;
	}

	// The run as one line of JSON (--record): what tools/improve.sh keeps in its history, and its page draws
	std::string quoted(const std::string& _s)
	{
		std::string o = "\"";
		for (unsigned char c : _s)
		{
			if (c == '"' || c == '\\') { o += '\\'; o += static_cast<char>(c); }
			else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
			else o += static_cast<char>(c);
		}
		return o + "\"";
	}
	std::string jnumber(double _v) { return std::isfinite(_v) ? number(_v) : "null"; }

	std::string tuningJson(const Tuning& _t)
	{
		std::string s = "{";
		for (const auto& f : kTuningFields) s += (s.size() > 1 ? "," : "") + quoted(f.name) + ":" + jnumber(_t.*f.value);
		return s + "}";
	}

	// each room: its match and the parts of it, or null without a fit
	std::string resultsJson(const Results& _r)
	{
		std::string s = "[";
		for (size_t i = 0; i < _r.size(); ++i)
		{
			const Result& r = _r[i];
			s += i ? "," : "";
			if (!r.ok) { s += "null"; continue; }
			const Match& m = r.match;
			s += "[" + jnumber(std::exp(r.loss())) + "," + jnumber(m.tone) + "," + jnumber(m.toneDb) + "," + jnumber(m.handOver) + "," + jnumber(m.stereo) + "," +
				 jnumber(m.density) + "," + jnumber(m.ringing) + "," + jnumber(1000 * r.earlySec) + "," + jnumber(r.fitSec) + "]";
		}
		return s + "]";
	}

	struct Step { int tried; double learn, gate; bool kept; std::string what; };

	bool record(const std::string& _path, const std::vector<Room>& _rooms, uint32_t _seed, double _minutes, const Tuning& _from, const Tuning& _to,
				const Results& _before, const Results* _after, const std::vector<Step>& _steps, int _tried, const Gain* _exam)
	{
		std::string s = "{\"seed\":" + std::to_string(_seed) + ",\"minutes\":" + jnumber(_minutes) + ",\"tried\":" + std::to_string(_tried);
		s += ",\"columns\":[\"match\",\"tone\",\"toneDb\",\"handOver\",\"stereo\",\"density\",\"ringing\",\"earlyMs\",\"fitSec\"]";
		s += ",\"constants\":[";
		for (size_t i = 0; i < std::size(kTuningFields); ++i)
		{
			const auto& f = kTuningFields[i];
			s += (i ? "," : "") + std::string("{\"name\":") + quoted(f.name) + ",\"min\":" + jnumber(f.min) + ",\"max\":" + jnumber(f.max) + ",\"what\":" + quoted(f.what) + "}";
		}
		s += "],\"from\":" + tuningJson(_from) + ",\"to\":" + tuningJson(_to) + ",\"rooms\":[";
		for (size_t i = 0; i < _rooms.size(); ++i)
			s += (i ? "," : "") + std::string("{\"name\":") + quoted(_rooms[i].name) + ",\"folder\":" + quoted(fs::path(_rooms[i].folder).filename().string()) +
				 ",\"group\":" + quoted(kGroupNames[_rooms[i].group]) + "}";
		s += "],\"before\":" + resultsJson(_before) + ",\"after\":" + (_after ? resultsJson(*_after) : std::string("null")) + ",\"steps\":[";
		for (size_t i = 0; i < _steps.size(); ++i)
			s += (i ? "," : "") + std::string("{\"tried\":") + std::to_string(_steps[i].tried) + ",\"learn\":" + jnumber(_steps[i].learn) + ",\"gate\":" + jnumber(_steps[i].gate) +
				 ",\"kept\":" + (_steps[i].kept ? "true" : "false") + ",\"what\":" + quoted(_steps[i].what) + "}";
		s += "],\"exam\":" + (_exam ? "{\"n\":" + std::to_string(_exam->n) + ",\"mean\":" + jnumber(_exam->mean) + ",\"error\":" + jnumber(_exam->error) + "}" : std::string("null")) + "}\n";
		std::ofstream o(_path);
		o << s;
		if (!o) std::cerr << _path << ": cannot write the record\n";
		return static_cast<bool>(o);
	}

	// the values into the table, everything else in it as it is
	bool write(const std::string& _path, const Tuning& _t)
	{
		std::ifstream in(_path);
		std::vector<std::string> lines;
		for (std::string l; std::getline(in, l);) lines.push_back(l);
		int found = 0;
		for (auto& l : lines)
			for (const auto& f : kTuningFields)
			{
				const std::string head = std::string("TUNE(") + f.name + ",";
				if (l.rfind(head, 0) != 0) continue;
				const size_t a = l.find_first_not_of(" \t", head.size()), b = l.find(',', a);
				if (a == std::string::npos || b == std::string::npos) continue;
				++found;
				if (std::stod(l.substr(a, b - a)) == _t.*f.value) continue;
				const size_t next = l.find_first_not_of(' ', b + 1);	// the columns stay where they are
				std::string left = l.substr(0, a) + number(_t.*f.value) + ",";
				left.resize(std::max(next, left.size() + 1), ' ');
				l = left + l.substr(next);
			}
		if (found != static_cast<int>(std::size(kTuningFields))) { std::cerr << _path << ": not the table this was built with\n"; return false; }
		std::ofstream out(_path);
		for (const auto& l : lines) out << l << "\n";
		return static_cast<bool>(out);
	}

	// a few constants, each moved by some of its range. _reach: how far, 1 for the first steps
	Tuning mutate(const Tuning& _t, const std::set<std::string>& _keep, double _reach, synth::Random& _rng)
	{
		std::vector<const TuningField*> free;
		for (const auto& f : kTuningFields)
			if (!_keep.count(f.name)) free.push_back(&f);
		Tuning t = _t;
		if (free.empty()) return t;
		const int many = _rng.integer(1, std::min<int>(3, static_cast<int>(free.size())));
		for (int i = 0; i < many; ++i)
		{
			const auto& f = *free[static_cast<size_t>(_rng.integer(0, static_cast<int>(free.size()) - 1))];
			const double step = 0.25 * _reach * _rng.normal();
			double& v = t.*f.value;
			if (f.min > 0) v *= std::pow(f.max / f.min, step);	// a ratio
			else v += (f.max - f.min) * step;
			v = std::clamp(std::stod(number(v)), f.min, f.max);	// what is written is what was measured
		}
		return t;
	}

	int usage()
	{
		std::cerr << "usage: reverbatim-tune <folder or ir.wav>... [--minutes M] [--write fit/Tuning.inc] [--set name=value]... [--keep name]... [--seed N] [--jobs N] [--networks N] [--each] [--most X] [--record run.json]\n"
					 "without --minutes it only measures. --set: start from another value. --keep: leave a constant as it is. --each: a line for every IR. --networks: how many to take the mean of while it looks\n"
					 "--most: fails (exits 1) when a folder's match is above X, or an IR in it is left out: a test, without --minutes\n"
					 "--record: the run as JSON, each IR before and after, the steps and the exam (tools/improve.sh keeps them)\n"
					 "the constants:\n";
		for (const auto& f : kTuningFields) std::cerr << "  " << f.name << " " << number(Tuning{}.*f.value) << " (" << number(f.min) << " .. " << number(f.max) << "): " << f.what << "\n";
		return 2;
	}
}

int main(int _argc, char** _argv)
{
	std::vector<std::string> paths;
	std::set<std::string> keep;
	std::string out, recordTo;
	Tuning now;
	double minutes = 0, most = 0;
	uint32_t seed = 1;
	int jobs = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 2);
	int networks = 4;
	bool each = false;
	auto known = [](const std::string& _n) { return std::find_if(std::begin(kTuningFields), std::end(kTuningFields), [&](const TuningField& _f) { return _n == _f.name; }); };
	try
	{
		for (int i = 1; i < _argc; ++i)
		{
			const std::string a = _argv[i];
			if (a == "--each") { each = true; continue; }
			if (a.rfind("--", 0) != 0) { paths.push_back(a); continue; }
			if (i + 1 >= _argc) return usage();
			const std::string v = _argv[++i];
			if (a == "--minutes") minutes = std::stod(v);
			else if (a == "--write") out = v;
			else if (a == "--record") recordTo = v;
			else if (a == "--seed") seed = static_cast<uint32_t>(std::stoul(v));
			else if (a == "--jobs") jobs = std::max(1, std::stoi(v));
			else if (a == "--most") most = std::stod(v);
			else if (a == "--networks") networks = std::max(1, std::stoi(v));
			else if (a == "--keep" && known(v) != std::end(kTuningFields)) keep.insert(v);
			else if (a == "--set" && v.find('=') != std::string::npos && known(v.substr(0, v.find('='))) != std::end(kTuningFields))
				now.*known(v.substr(0, v.find('=')))->value = std::stod(v.substr(v.find('=') + 1));
			else return usage();
		}
	}
	catch (const std::exception&) { return usage(); }
	if (paths.empty()) return usage();
	std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);

	// the IRs. One that is there twice counts once: it must not be learnt from in one group and examined in another
	std::vector<Room> rooms;
	std::set<std::string> seen;
	size_t leftOut = 0;
	for (const auto& p : paths)
	{
		std::vector<fs::path> files;
		if (fs::is_directory(p)) { for (const auto& e : fs::recursive_directory_iterator(p)) if (e.is_regular_file()) files.push_back(e.path()); }
		else files.push_back(p);
		std::sort(files.begin(), files.end());
		std::vector<std::pair<std::string, Room>> found;
		for (const auto& f : files)
		{
			std::string ext = f.extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if ((ext != ".wav" && ext != ".aif" && ext != ".aiff") || f.filename().string().rfind("._", 0) == 0) continue;	// not the Mac's resource forks
			Room r;
			r.name = f.stem().string();
			r.folder = fs::is_directory(p) ? fs::path(p).lexically_normal().string() : f.parent_path().string();
			if (!r.folder.empty() && r.folder.back() == '/') r.folder.pop_back();
			std::string error;
			if (!wav::read(f.string(), r.ir, &error)) { std::printf("left out: %s: %s\n", r.name.c_str(), error.c_str()); ++leftOut; continue; }
			const std::string hash = wav::hash(r.ir);
			if (seen.insert(hash).second) found.push_back({ hash, std::move(r) });
		}
		// dealt by what is in them, not by their names, and the same every time
		std::sort(found.begin(), found.end(), [](const auto& _a, const auto& _b) { return _a.first < _b.first; });
		for (auto& f : found) rooms.push_back(std::move(f.second));
	}
	// the first fits say where each IR is handed over, which its yardstick is made for. Kept: with the constants as
	// they are, they are what is measured
	std::vector<Result> first(rooms.size());
	std::vector<Fit> fits(rooms.size());
	parallel(rooms.size(), jobs, [&](size_t _i) { first[_i] = play(rooms[_i], Tuning{}, -1, &fits[_i]); });
	std::vector<Room> usable;
	std::string folder;
	size_t dealt = 0;
	for (size_t i = 0; i < rooms.size(); ++i)
	{
		if (!first[i].ok) { std::printf("left out: %s: the fitter refuses it\n", rooms[i].name.c_str()); ++leftOut; continue; }
		if (rooms[i].folder != folder) { folder = rooms[i].folder; dealt = 0; }
		rooms[i].group = kDeal[dealt++ % std::size(kDeal)];
		first[usable.size()] = first[i];
		if (usable.size() != i) fits[usable.size()] = std::move(fits[i]);	// not onto itself: that would empty it
		usable.push_back(std::move(rooms[i]));
	}
	rooms = std::move(usable);
	g_doing = "measuring the IRs";
	parallel(rooms.size(), jobs, [&](size_t _i) { rooms[_i].reference = std::make_unique<Reference>(rooms[_i].ir, first[_i].handSec); });
	std::set<std::string> folders;
	for (const Room& r : rooms) folders.insert(r.folder);

	const Tuning start = now;
	std::printf("%zu IRs, %d at a time\n", rooms.size(), jobs);
	bool asFirst = true;
	for (const auto& f : kTuningFields) asFirst = asFirst && now.*f.value == Tuning{}.*f.value;
	Results before;
	if (asFirst)
	{
		before.assign(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(rooms.size()));
		g_doing = "comparing the fits with their IRs";
		parallel(rooms.size(), jobs, [&](size_t _i) { score(rooms[_i], fits[_i], before[_i]); });
	}
	else before = measure(rooms, { now }, { Learn, Gate, Exam }, jobs)[0];
	fits.clear();
	table(rooms, before, each, minutes > 0);
	if (most > 0)
	{
		bool fine = leftOut == 0;
		if (!fine) std::printf("FAIL: %zu IRs left out\n", leftOut);
		for (const auto& f : folders)
		{
			double log = 0;
			int n = 0;
			for (size_t i = 0; i < rooms.size(); ++i)
				if (rooms[i].folder == f && before[i].ok) { log += before[i].loss(); ++n; }
			if (n && std::exp(log / n) > most) { std::printf("FAIL: %s: %.2f, above %s\n", f.c_str(), std::exp(log / n), number(most).c_str()); fine = false; }
		}
		if (!fine) return 1;
	}
	std::vector<Step> steps;
	if (minutes <= 0) return recordTo.empty() || record(recordTo, rooms, seed, minutes, now, now, before, nullptr, steps, 0, nullptr) ? 0 : 1;

	// A longer early part is always closer, as it is the IR itself: but no control acts on it. So that is not a way to improve
	g_doing = "where it starts from";
	Results best = measure(rooms, { now }, { Learn, Gate }, jobs, networks)[0];
	const double mostEarly[kGroups] = { 1.01 * meanEarly(rooms, best, Learn), 1.01 * meanEarly(rooms, best, Gate), 0 };
	synth::Random rng(seed);
	double reach = 1;
	const size_t many = 6;	// changes tried at a time
	const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(60 * minutes);
	int tried = 0, kept = 0;
	while (std::chrono::steady_clock::now() < end)
	{
		const double left = std::chrono::duration<double>(end - std::chrono::steady_clock::now()).count();
		g_doing = std::to_string(tried) + " tried, " + std::to_string(kept) + " kept, " + clock(left) + " left to look: " + std::to_string(many) + " changes, each IR fitted with each";
		std::vector<Tuning> tunings;
		for (size_t i = 0; i < many; ++i) tunings.push_back(mutate(now, keep, reach, rng));
		const auto results = measure(rooms, tunings, { Learn }, jobs, networks);
		tried += static_cast<int>(many);
		size_t top = many;
		Gain most;
		for (size_t i = 0; i < many; ++i)
		{
			const Gain g = gain(rooms, best, results[i], { Learn });
			if (meanEarly(rooms, results[i], Learn) <= mostEarly[Learn] && g.mean > most.mean && g.mean > 1.5 * g.error) { most = g; top = i; }
		}
		if (top == many) { reach = std::max(0.15, 0.93 * reach); continue; }

		g_doing = std::to_string(tried) + " tried, " + std::to_string(kept) + " kept: the best of them, fitted to the gate group";
		Results r = measure(rooms, { tunings[top] }, { Gate }, jobs, networks)[0];
		for (size_t i = 0; i < rooms.size(); ++i)
			if (rooms[i].group == Learn) r[i] = results[top][i];
		const Gain gate = gain(rooms, best, r, { Gate }), both = gain(rooms, best, r, { Learn, Gate });
		bool ok = meanEarly(rooms, r, Gate) <= mostEarly[Gate] && gate.mean > 0 && both.mean > 2 * both.error;
		for (const auto& f : folders) ok = ok && gain(rooms, best, r, { Gate }, f).mean > -0.01;
		std::printf("%5d tried: learn %.1f %% closer, gate %.1f %%: %s (%s)\n", tried, 100 * most.mean, 100 * gate.mean, ok ? "kept" : "not kept", differences(now, tunings[top]).c_str());
		steps.push_back({ tried, most.mean, gate.mean, ok, differences(now, tunings[top]) });
		if (!ok) continue;
		best = std::move(r);
		now = tunings[top];
		reach = std::min(1.0, 1.3 * reach);
		++kept;
	}

	std::printf("\n%d changes tried, %d kept: %s\n", tried, kept, differences(start, now).c_str());
	if (!kept) return recordTo.empty() || record(recordTo, rooms, seed, minutes, start, now, before, nullptr, steps, tried, nullptr) ? 0 : 1;
	g_doing = "all of them, with the new constants";
	const Results after = measure(rooms, { now }, { Learn, Gate, Exam }, jobs)[0];
	table(rooms, after, each, true);
	g_doing = "the exam";
	const auto exams = measure(rooms, { start, now }, { Exam }, jobs, networks);
	const Gain exam = gain(rooms, exams[0], exams[1], { Exam });
	const bool passed = exam.n > 0 && exam.mean > 0;
	std::printf("the exam, %d IRs that had no say: %.1f %% closer (+- %.1f): %s\n", exam.n, 100 * exam.mean, 100 * exam.error, passed ? "passed" : "not passed, so nothing is written");
	if (!recordTo.empty()) record(recordTo, rooms, seed, minutes, start, now, before, &after, steps, tried, &exam);
	return passed && !out.empty() && !write(out, now) ? 1 : 0;
}
