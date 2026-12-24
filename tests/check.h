#pragma once

#include <cstdio>
#include <cstdlib>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

inline int Report(const char* a_name)
{
	if (failures)
		std::printf("%s: %d check(s) failed\n", a_name, failures);
	else
		std::printf("%s: all checks passed\n", a_name);
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
