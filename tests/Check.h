// What both test programs count with: every check prints a line, and one that failed makes the program fail.
#pragma once
#include <cstdio>

inline int g_failed = 0;

inline void check(bool _ok, const char* _what, double _value = 0)
{
	std::printf("%s  %s (%.3f)\n", _ok ? "ok  " : "FAIL", _what, _value);
	if (!_ok) ++g_failed;
}

// the last line, and what main() returns
inline int checked()
{
	std::printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
	return g_failed ? 1 : 0;
}
