#pragma once
#include <cstddef>

namespace reverbatim
{
	inline size_t nextPow2(size_t _n)
	{
		size_t p = 1;
		while (p < _n) p <<= 1;
		return p;
	}
}
