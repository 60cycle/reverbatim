#pragma once
// Zero-latency convolution for the early part (up to a quarter of a second): the first block of taps runs directly,
// the rest as uniformly partitioned overlap-save FFT convolution, whose one block of latency the
// direct part covers. Two stereo kernels mix into the one that runs: gainA * A - gainB * B, mixed again
// only when a gain moves or a kernel changes, so the early/late balance costs nothing while it stands still.
// New kernels are faded to while it plays: swapped at once, they click.
#include <array>
#include <complex>
#include <vector>

#include "../core/Fft.h"

namespace reverbatim
{
	class Convolver
	{
	public:
		static constexpr size_t B = 64;	// block and partition length

		static constexpr size_t kBins = B + 1;	// of 2B: the rest of a real signal's spectrum mirrors these

		// one spectrum after another, the real and the imaginary parts apart: the products then run as vectors
		struct Spectra
		{
			std::vector<float> re, im;
			void assign(size_t _count) { re.assign(_count * kBins, 0.0f); im.assign(_count * kBins, 0.0f); }
		};

		struct Kernel
		{
			std::array<std::vector<float>, 2> head;	// taps [0, B)
			std::array<Spectra, 2> parts;	// taps [B(p+1), B(p+2)), spectra of 2B
			size_t partitions = 0;
		};

		static Kernel makeKernel(const std::array<std::vector<float>, 2>& _taps);

		void prepare(size_t _maxPartitions);
		void reset();
		// the kernels must stay alive while they are set. The last ones need not: what runs is a mix of its own, which fades over
		void setKernels(const Kernel* _a, const Kernel* _b);
		void setGains(float _a, float _b) { m_targetA = _a; m_targetB = _b; }	// glides there
		void settle();	// kernels and gains there at once: for when nothing plays
		void process(const float* _in, float* _outL, float* _outR, size_t _n);

	private:
		static constexpr int kFadeBlocks = 48;	// 64 ms at 48 kHz

		void block();
		void updateMix(float _part);	// moves what runs this part of the way to the kernels and gains that are set

		Fft<float> m_fft{ 2 * B };
		const Kernel* m_a = nullptr;
		const Kernel* m_b = nullptr;
		float m_targetA = 1, m_targetB = 1, m_gainA = 1, m_gainB = 1;

		Spectra m_fdl;	// input spectra, newest at m_fdlPos
		size_t m_maxParts = 1, m_fdlPos = 0;
		std::array<Spectra, 2> m_mix;	// gainA * A - gainB * B, per partition
		size_t m_mixParts = 0;
		int m_fade = 0;	// blocks until it runs the kernels that are set
		std::array<std::array<float, B>, 2> m_head{};	// gainA*headA - gainB*headB
		std::array<float, 2 * B> m_in{};	// the last block, and the one that is filling up
		std::array<std::array<float, B>, 2> m_tail{};	// the FFT part of the output for the current block
		size_t m_pos = 0;
		std::vector<std::complex<float>> m_work;
	};
}
