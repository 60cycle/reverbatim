#include "Report.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <iomanip>

namespace reverbatim
{
	namespace
	{
		constexpr double kTakesDensity = 0.05;	// nedError of two takes of one room (the tests measure it)

		// the decay curves of a band in absolute dB, compared from te until the target's has fallen _rangeDb: how far apart they are
		double curveError(const Analysis& _t, const Analysis& _m, int _k, size_t _teMs, double _rangeDb)
		{
			double sum = 0;
			size_t cnt = 0;
			const size_t nch = std::min(_t.channels.size(), _m.channels.size());
			for (size_t c = 0; c < nch; ++c)
			{
				const auto& et = _t.channels[c].bands[_k].edcDb;
				const auto& em = _m.channels[c].bands[_k].edcDb;
				if (_teMs >= et.size()) continue;
				const float floorDb = et[_teMs] - static_cast<float>(_rangeDb);
				for (size_t i = _teMs; i < et.size() && i < em.size() && et[i] >= floorDb; ++i)
				{
					sum += std::abs(et[i] - em[i]);
					++cnt;
				}
			}
			return cnt ? sum / static_cast<double>(cnt) : 0;
		}

		// texture: a stretch of tail from 50 ms past te, as long as the band's decay stays clear of the noise
		void compareTexture(Report& _r, const wav::Audio& _target, const wav::Audio& _model, const Analysis& _t, const Analysis& _m, const BandArray& _range)
		{
			int n = 0;
			const size_t nch = std::min<size_t>({ 2, _target.channels.size(), _model.channels.size() });
			for (int k = 0; k < kBands; ++k)
			{
				BandReport& b = _r.bands[k];
				if (!b.valid || b.targetT60 <= 0) continue;
				const double seconds = b.targetT60 * std::min(0.45, (_range[k] - 5) / 60);
				const size_t length = static_cast<size_t>(std::min(seconds, 1.0) * _target.rate);
				const double lo = bandHz(k) / std::pow(2.0, 1.0 / 3), hi = bandHz(k) * std::pow(2.0, 1.0 / 3);
				double tt = 0, tm = 0;
				bool ok = true;
				for (size_t c = 0; c < nch && ok; ++c)
				{
					const size_t from = static_cast<size_t>((_t.teSec + 0.05) * _target.rate);
					const std::vector<double> xt(_target.channels[c].begin() + static_cast<long>(std::min(_t.start, _target.frames())), _target.channels[c].end());
					const std::vector<double> xm(_model.channels[c].begin() + static_cast<long>(std::min(_m.start, _model.frames())), _model.channels[c].end());
					const double a = tailTexture(xt, _target.rate, from, length, b.targetT60, lo, hi);
					const double bb = tailTexture(xm, _model.rate, from, length, b.targetT60, lo, hi);
					ok = a > 0 && bb > 0;
					tt += a / static_cast<double>(nch);
					tm += bb / static_cast<double>(nch);
				}
				if (!ok) continue;
				b.targetTexture = tt;
				b.modelTexture = tm;
				_r.targetTexture += tt;
				_r.modelTexture += tm;
				++n;
			}
			if (n) { _r.targetTexture /= n; _r.modelTexture /= n; }
		}

		// how far apart the echo densities are, over the half second from te
		double densityError(const Analysis& _t, const Analysis& _m, size_t _teMs)
		{
			double sum = 0;
			size_t cnt = 0;
			for (size_t i = _teMs; i < _teMs + 500 && i < _t.ned.size() && i < _m.ned.size(); ++i, ++cnt) sum += std::abs(_t.ned[i] - _m.ned[i]);
			return cnt ? sum / static_cast<double>(cnt) : 0;
		}
	}

	namespace
	{
		AnalysisOptions from(double _teSec)
		{
			AnalysisOptions o;
			o.teSec = _teSec;
			return o;
		}
	}

	Reference::Reference(const wav::Audio& _target, double _teSec)
		: m_target(_target), m_t(analyse(_target, from(_teSec))), m_range(rangesOf(m_t)), m_match(_target, m_t.start, m_t.teSec) {}

	Report Reference::compare(const wav::Audio& _model, bool _modelNoiseFree) const
	{
		Report r;
		const Analysis& t = m_t;
		const BandArray& range = m_range;
		AnalysisOptions mo;
		mo.teSec = t.teSec;
		mo.noiseFree = _modelNoiseFree;
		mo.rangeDb = &range;
		const Analysis m = analyse(_model, mo);

		r.teSec = t.teSec;
		r.targetCorrelation = t.tailCorrelation;
		r.modelCorrelation = m.tailCorrelation;
		const size_t teMs = static_cast<size_t>(t.teSec * 1000);
		for (int k = 0; k < kBands; ++k)
		{
			BandReport& b = r.bands[k];
			b.valid = t.valid(k);
			b.targetT60 = t.t60(k);
			b.modelT60 = m.t60(k);
			b.t60ErrorPct = b.targetT60 > 0 ? 100.0 * (b.modelT60 - b.targetT60) / b.targetT60 : 0;
			b.rangeDb = range[k];
			const double bandwidth = bandHz(k) / std::sqrt(2.0);	// one octave wide: f/sqrt2 .. f*sqrt2
			const double tau = b.targetT60 / (6 * std::log(10.0));
			b.spreadDb = b.targetT60 > 0 ? 10 / std::log(10.0) / std::sqrt(std::max(1e-9, bandwidth * tau)) : 0;
			b.edcErrorDb = curveError(t, m, k, teMs, range[k]);
			if (b.valid)
			{
				r.worstT60ErrorPct = std::max(r.worstT60ErrorPct, std::abs(b.t60ErrorPct));
				r.worstEdcErrorDb = std::max(r.worstEdcErrorDb, b.edcErrorDb);
			}
		}
		compareTexture(r, m_target, _model, t, m, range);
		r.nedError = densityError(t, m, teMs);
		r.match = m_match.against(_model, m.start);
		r.match.density = r.nedError / kTakesDensity;
		r.match.ringing = std::max(0.0, r.modelTexture - std::max(1.0, r.targetTexture)) / 0.1;
		return r;
	}

	std::string Report::text() const
	{
		std::ostringstream o;
		o.imbue(std::locale::classic());
		o << std::fixed;
		o << "te " << std::setprecision(0) << teSec * 1000 << " ms\n";
		o << "  band   T60 IR  T60 model   error   EDC err  spread  range   ringing IR  model\n";
		for (int k = 0; k < kBands; ++k)
		{
			const BandReport& b = bands[k];
			const double hz = bandHz(k);
			o << std::setw(6);
			if (hz >= 1000) o << std::setprecision(0) << hz / 1000 << "k";
			else o << std::setprecision(0) << hz << " ";
			o << std::setprecision(2) << std::setw(8) << b.targetT60 << " s" << std::setw(8) << b.modelT60 << " s"
			  << std::setprecision(1) << std::setw(7) << b.t60ErrorPct << " %" << std::setw(7) << b.edcErrorDb << " dB" << std::setw(6) << b.spreadDb << " dB"
			  << std::setprecision(0) << std::setw(5) << b.rangeDb << " dB";
			if (b.targetTexture > 0) o << std::setprecision(2) << std::setw(13) << b.targetTexture << std::setw(7) << b.modelTexture;
			o << (b.valid ? "" : "  (not measurable)") << "\n";
		}
		o << std::setprecision(2) << "echo density error " << nedError << ", tail correlation IR " << targetCorrelation
		  << " model " << modelCorrelation << "\n";
		if (targetTexture > 0) o << std::setprecision(2) << "ringing (1 = as dense as noise) IR " << targetTexture << " model " << modelTexture << "\n";
		o << std::setprecision(1) << "worst T60 error " << worstT60ErrorPct << " %, worst EDC error " << worstEdcErrorDb << " dB\n";
		o << matchText(match, true);
		return o.str();
	}

	std::string matchText(const Match& _m, bool _detail)
	{
		if (!_m.cells) return {};
		std::ostringstream o;
		o.imbue(std::locale::classic());
		o << std::fixed << std::setprecision(2);
		const double total = _m.total();
		o << "match " << total << ": " << Match::say(total);
		if (total > 1.3 && *_m.furthest()) o << ", furthest off in " << _m.furthest();
		o << (total <= 1 ? "\n" : " (1 = as close as a second recording of the room)\n");
		if (_detail)
			o << "  tone " << _m.tone << " (" << std::setprecision(1) << _m.toneDb << " dB)" << std::setprecision(2) << ", hand-over " << _m.handOver << ", stereo " << _m.stereo
			  << ", echo density " << _m.density << ", ringing " << _m.ringing << " (0 = none added)\n";
		return o.str();
	}
}
