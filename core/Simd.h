#pragma once
// Two doubles in one register, on what every processor the plugin runs on has (SSE2 on x86-64, NEON on ARM64):
// for the loops a compiler does not make vectors of by itself, or not the same way twice.
#include <cstddef>

#if defined(__SSE2__) || defined(_M_X64)
 #include <emmintrin.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
 #include <arm_neon.h>
#endif

namespace reverbatim
{
	struct Double2
	{
#if defined(__SSE2__) || defined(_M_X64)
		__m128d v;
		static Double2 load(const double* _p) { return { _mm_loadu_pd(_p) }; }
		static Double2 both(double _x) { return { _mm_set1_pd(_x) }; }
		void store(double* _p) const { _mm_storeu_pd(_p, v); }
		friend Double2 operator+(Double2 _a, Double2 _b) { return { _mm_add_pd(_a.v, _b.v) }; }
		friend Double2 operator-(Double2 _a, Double2 _b) { return { _mm_sub_pd(_a.v, _b.v) }; }
		friend Double2 operator*(Double2 _a, Double2 _b) { return { _mm_mul_pd(_a.v, _b.v) }; }
		// (a, b) -> (a + b, a - b)
		Double2 sumAndDifference() const { return { _mm_add_pd(_mm_unpacklo_pd(v, v), _mm_xor_pd(_mm_unpackhi_pd(v, v), _mm_set_pd(-0.0, 0.0))) }; }
#elif defined(__aarch64__) || defined(_M_ARM64)
		float64x2_t v;
		static Double2 load(const double* _p) { return { vld1q_f64(_p) }; }
		static Double2 both(double _x) { return { vdupq_n_f64(_x) }; }
		void store(double* _p) const { vst1q_f64(_p, v); }
		friend Double2 operator+(Double2 _a, Double2 _b) { return { vaddq_f64(_a.v, _b.v) }; }
		friend Double2 operator-(Double2 _a, Double2 _b) { return { vsubq_f64(_a.v, _b.v) }; }
		friend Double2 operator*(Double2 _a, Double2 _b) { return { vmulq_f64(_a.v, _b.v) }; }
		Double2 sumAndDifference() const { return { vpaddq_f64(v, vcombine_f64(vget_low_f64(v), vneg_f64(vget_high_f64(v)))) }; }
#else
		double a, b;
		static Double2 load(const double* _p) { return { _p[0], _p[1] }; }
		static Double2 both(double _x) { return { _x, _x }; }
		void store(double* _p) const { _p[0] = a; _p[1] = b; }
		friend Double2 operator+(Double2 _a, Double2 _b) { return { _a.a + _b.a, _a.b + _b.b }; }
		friend Double2 operator-(Double2 _a, Double2 _b) { return { _a.a - _b.a, _a.b - _b.b }; }
		friend Double2 operator*(Double2 _a, Double2 _b) { return { _a.a * _b.a, _a.b * _b.b }; }
		Double2 sumAndDifference() const { return { a + b, a - b }; }
#endif
	};
}
