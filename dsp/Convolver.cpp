#include "Convolver.h"

#include <algorithm>
#include <cmath>

namespace reverbatim
{
	Convolver::Kernel Convolver::makeKernel(const std::array<std::vector<float>, 2>& _taps)
	{
		Kernel k;
		Fft<float> fft(2 * B);
		std::vector<std::complex<float>> work(2 * B);
		const size_t len = std::max(_taps[0].size(), _taps[1].size());
		k.partitions = len > B ? (len - B + B - 1) / B : 0;
		for (int c = 0; c < 2; ++c)
		{
			const auto& t = _taps[c];
			k.head[c].assign(B, 0.0f);
			for (size_t i = 0; i < B && i < t.size(); ++i) k.head[c][i] = t[i];
			k.parts[c].assign(k.partitions);
			for (size_t p = 0; p < k.partitions; ++p)
			{
				std::fill(work.begin(), work.end(), std::complex<float>{});
				for (size_t i = 0; i < B; ++i)
				{
					const size_t j = B * (p + 1) + i;
					if (j < t.size()) work[i] = t[j];
				}
				fft.transform(work.data(), false);
				for (size_t i = 0; i < kBins; ++i)
				{
					k.parts[c].re[p * kBins + i] = work[i].real();
					k.parts[c].im[p * kBins + i] = work[i].imag();
				}
			}
		}
		return k;
	}

	void Convolver::prepare(size_t _maxPartitions)
	{
		m_maxParts = std::max<size_t>(1, _maxPartitions);
		m_fdl.assign(m_maxParts);
		for (auto& m : m_mix) m.assign(m_maxParts);
		m_mixParts = 0;
		m_fade = kFadeBlocks;	// the mix is empty: to be made again
		m_work.assign(2 * B, {});
		reset();
	}

	void Convolver::reset()
	{
		m_fdl.assign(m_maxParts);	// the same size: no allocation
		m_fdlPos = 0;
		m_in.fill(0);
		for (auto& t : m_tail) t.fill(0);
		m_pos = 0;
		settle();
	}

	void Convolver::settle()
	{
		if (!m_fade && m_gainA == m_targetA && m_gainB == m_targetB) return;
		m_gainA = m_targetA;
		m_gainB = m_targetB;
		m_fade = 0;
		updateMix(1);
	}

	void Convolver::setKernels(const Kernel* _a, const Kernel* _b)
	{
		m_a = _a;
		m_b = _b;
		m_fade = kFadeBlocks;
	}

	void Convolver::updateMix(float _part)
	{
		const size_t pa = m_a ? std::min(m_a->partitions, m_maxParts) : 0;
		const size_t pb = m_b ? std::min(m_b->partitions, m_maxParts) : 0;
		const float keep = 1 - _part, a = _part * m_gainA, b = _part * m_gainB;
		auto mix = [=](float* _m, size_t _n, const float* _a, size_t _na, const float* _b, size_t _nb)
		{
			for (size_t i = 0; i < _n; ++i) _m[i] *= keep;
			for (size_t i = 0; i < _na; ++i) _m[i] += a * _a[i];
			for (size_t i = 0; i < _nb; ++i) _m[i] -= b * _b[i];
		};
		const size_t parts = std::max({ m_mixParts, pa, pb });	// beyond m_mixParts it is all zeros
		for (size_t c = 0; c < 2; ++c)
		{
			mix(m_head[c].data(), B, m_a ? m_a->head[c].data() : nullptr, m_a ? B : 0, m_b ? m_b->head[c].data() : nullptr, m_b ? B : 0);
			for (const auto part : { &Spectra::re, &Spectra::im })
				mix((m_mix[c].*part).data(), parts * kBins, m_a ? (m_a->parts[c].*part).data() : nullptr, pa * kBins, m_b ? (m_b->parts[c].*part).data() : nullptr, pb * kBins);
		}
		m_mixParts = _part < 1 ? parts : std::max(pa, pb);
	}

	void Convolver::process(const float* _in, float* _outL, float* _outR, size_t _n)
	{
		while (_n > 0)
		{
			const size_t n = std::min(_n, B - m_pos);
			const float* x = m_in.data() + B + m_pos;
			std::copy_n(_in, n, m_in.begin() + static_cast<std::ptrdiff_t>(B + m_pos));
			for (size_t c = 0; c < 2; ++c)
			{
				// tap by tap over the samples, not sample by sample over the taps: sums the compiler makes vectors of
				std::array<float, B> y;
				std::copy_n(m_tail[c].begin() + static_cast<std::ptrdiff_t>(m_pos), n, y.begin());
				for (size_t k = 0; k < B; k += 4)
				{
					const float h0 = m_head[c][k], h1 = m_head[c][k + 1], h2 = m_head[c][k + 2], h3 = m_head[c][k + 3];
					const float* z = x - k - 3;
					for (size_t i = 0; i < n; ++i) y[i] += h0 * z[i + 3] + h1 * z[i + 2] + h2 * z[i + 1] + h3 * z[i];
				}
				std::copy_n(y.begin(), n, c == 0 ? _outL : _outR);
			}
			_in += n;
			_outL += n;
			_outR += n;
			_n -= n;
			if ((m_pos += n) == B)
			{
				block();
				m_pos = 0;
			}
		}
	}

	void Convolver::block()
	{
		// gains glide a quarter of the way per block (about 5 ms at 48 kHz)
		auto glide = [](float& _g, float _t) { _g = std::abs(_t - _g) < 1e-4f ? _t : _g + 0.25f * (_t - _g); };
		const float oldA = m_gainA, oldB = m_gainB;
		glide(m_gainA, m_targetA);
		glide(m_gainB, m_targetB);
		if (m_fade > 0) updateMix(1.0f / static_cast<float>(m_fade--));	// the last step, 1, lands on them exactly
		else if (oldA != m_gainA || oldB != m_gainB) updateMix(1);

		std::copy(m_in.begin(), m_in.end(), m_work.begin());
		m_fft.transform(m_work.data(), false);
		m_fdlPos = (m_fdlPos + 1) % m_maxParts;
		for (size_t i = 0; i < kBins; ++i)
		{
			m_fdl.re[m_fdlPos * kBins + i] = m_work[i].real();
			m_fdl.im[m_fdlPos * kBins + i] = m_work[i].imag();
		}
		std::copy_n(m_in.begin() + B, B, m_in.begin());

		float re[2][kBins] = {}, im[2][kBins] = {};
		for (size_t c = 0; c < 2; ++c)
			for (size_t p = 0; p < m_mixParts; ++p)
			{
				const size_t at = (m_fdlPos >= p ? m_fdlPos - p : m_fdlPos + m_maxParts - p) * kBins;
				const float* xr = &m_fdl.re[at];
				const float* xi = &m_fdl.im[at];
				const float* kr = &m_mix[c].re[p * kBins];
				const float* ki = &m_mix[c].im[p * kBins];
				for (size_t i = 0; i < kBins; ++i)
				{
					re[c][i] += xr[i] * kr[i] - xi[i] * ki[i];
					im[c][i] += xr[i] * ki[i] + xi[i] * kr[i];
				}
			}

		// both sides are real: one inverse transform does left + j right
		for (size_t i = 0; i < kBins; ++i)
		{
			m_work[i] = { re[0][i] - im[1][i], im[0][i] + re[1][i] };
			if (i > 0 && i < B) m_work[2 * B - i] = { re[0][i] + im[1][i], re[1][i] - im[0][i] };
		}
		m_fft.transform(m_work.data(), true);
		for (size_t i = 0; i < B; ++i)
		{
			m_tail[0][i] = m_work[B + i].real();
			m_tail[1][i] = m_work[B + i].imag();
		}
	}
}
