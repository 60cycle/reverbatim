#pragma once
// Radix-2 complex FFT, in place. Small and dependency free: used for analysis (double)
// and for the partitioned convolution (float).
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

namespace reverbatim
{
	template <typename T>
	class Fft
	{
	public:
		explicit Fft(size_t _size = 0) { setSize(_size); }

		void setSize(size_t _size)
		{
			m_size = _size;
			m_twiddle.resize(_size / 2);
			for (size_t i = 0; i < _size / 2; ++i)
			{
				const double a = -2.0 * M_PI * static_cast<double>(i) / static_cast<double>(_size);
				m_twiddle[i] = { static_cast<T>(std::cos(a)), static_cast<T>(std::sin(a)) };
			}
			m_rev.resize(_size);
			size_t bits = 0;
			while ((size_t(1) << bits) < _size) ++bits;
			for (size_t i = 0; i < _size; ++i)
			{
				size_t r = 0;
				for (size_t b = 0; b < bits; ++b)
					if (i & (size_t(1) << b)) r |= size_t(1) << (bits - 1 - b);
				m_rev[i] = r;
			}
		}

		size_t size() const { return m_size; }

		// forward: e^{-j...}; inverse: e^{+j...} and scaled by 1/N
		void transform(std::complex<T>* _x, bool _inverse) const { transform(_x, _inverse, m_size); }

		// a shorter one, by the same tables: what they hold for it is every by-th entry
		void transform(std::complex<T>* _x, bool _inverse, size_t _size) const
		{
			const size_t n = _size, by = m_size / _size;
			for (size_t i = 0; i < n; ++i)
				if (const size_t r = m_rev[i] / by; i < r) std::swap(_x[i], _x[r]);
			for (size_t len = 2; len <= n; len <<= 1)
			{
				const size_t half = len / 2, step = m_size / len;
				for (size_t i = 0; i < n; i += len)
					for (size_t j = 0; j < half; ++j)
					{
						// the product written out: std::complex's own also looks after infinities, at twice the time
						const T wr = m_twiddle[j * step].real(), wi = _inverse ? -m_twiddle[j * step].imag() : m_twiddle[j * step].imag();
						const std::complex<T> u = _x[i + j], x = _x[i + j + half];
						const std::complex<T> v(x.real() * wr - x.imag() * wi, x.real() * wi + x.imag() * wr);
						_x[i + j] = u + v;
						_x[i + j + half] = u - v;
					}
			}
			if (_inverse)
			{
				const T s = T(1) / static_cast<T>(n);
				for (size_t i = 0; i < n; ++i) _x[i] *= s;
			}
		}

	private:
		size_t m_size = 0;
		std::vector<std::complex<T>> m_twiddle;
		std::vector<size_t> m_rev;
	};
}
