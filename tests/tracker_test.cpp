#include "../src/Tracker.h"
#include <cstdio>
#include <cstdlib>

using namespace SilentRadioFix;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

int main()
{
	const double dt = 2.0;
	using Scenes = std::vector<SceneState>;

	{  // quest stopped = off, never silent
		Station s; Verdict v{};
		for (int i = 0; i < 500; ++i) v = s.Update(false, Scenes{ { 1, false, 0, true } }, dt);
		CHECK(v == Verdict::kOff);
	}
	{  // healthy: one phase change every ~3 minutes for 3 hours
		Station s; bool ok = true;
		for (int i = 0; i < 5400; ++i) ok &= s.Update(true, Scenes{ { 1, true, std::uint32_t(i / 90), true } }, dt) == Verdict::kAlive;
		CHECK(ok);
	}
	{  // short gap between chained scenes is tolerated, then the station carries on
		Station s; s.Update(true, Scenes{ { 1, true, 0, true }, { 2, false, 0, false } }, dt);
		for (int i = 0; i < 10; ++i) CHECK(s.Update(true, Scenes{ { 1, false, 0, true }, { 2, false, 0, false } }, dt) == Verdict::kGap);
		CHECK(s.Update(true, Scenes{ { 1, false, 0, true }, { 2, true, 0, false } }, dt) == Verdict::kAlive);
		CHECK(s.QuietFor() == 0.0);
	}
	{  // dies mid-session: silent at 60s, restart candidate is the last scene heard
		Station s; const Scenes dead{ { 1, false, 0, true }, { 2, false, 0, false } };
		s.Update(true, Scenes{ { 1, false, 0, true }, { 2, true, 3, false } }, dt);
		int n = 0; while (s.Update(true, dead, dt) != Verdict::kSilent) ++n;
		CHECK(n == 29); CHECK(s.WasHeard()); CHECK(s.RestartCandidate(dead) == 2u);
	}
	{  // already dead when the save loads (the case we care about)
		Station s; const Scenes dead{ { 5, false, 0, false }, { 7, false, 0, true } };
		Verdict v{}; for (int i = 0; i < 30; ++i) v = s.Update(true, dead, dt);
		CHECK(v == Verdict::kSilent); CHECK(!s.WasHeard()); CHECK(s.RestartCandidate(dead) == 7u);
		CHECK(Station{}.RestartCandidate(Scenes{ { 5 }, { 6 } }) == 5u); CHECK(!Station{}.RestartCandidate({}));
	}
	{  // racing: a new track about every second, then it recovers without flicker
		Station s; Verdict v{}; std::uint32_t p = 0;
		for (int i = 0; i < 40; ++i) v = s.Update(true, Scenes{ { 1, true, p += 2, true } }, dt);
		CHECK(v == Verdict::kRacing);
		int flips = 0; Verdict last = v;
		for (int i = 0; i < 60; ++i) { v = s.Update(true, Scenes{ { 1, true, p, true } }, dt); flips += v != last; last = v; }
		CHECK(v == Verdict::kAlive); CHECK(flips == 1);
	}
	{  // short host lines every 5s must not count as racing
		Station s; bool ok = true;
		for (int i = 0; i < 900; ++i) ok &= s.Update(true, Scenes{ { 1, true, std::uint32_t(i * 2 / 5), true } }, dt) == Verdict::kAlive;
		CHECK(ok);
	}
	{  // stuck on one track: fine at 40 min, flagged past 45
		Station s; Verdict v{};
		for (int i = 0; i < 1200; ++i) v = s.Update(true, Scenes{ { 1, true, 4, true } }, dt);
		CHECK(v == Verdict::kAlive);
		for (int i = 0; i < 200; ++i) v = s.Update(true, Scenes{ { 1, true, 4, true } }, dt);
		CHECK(v == Verdict::kFrozen);
	}
	{  // story shuts a station down after it was silent: goes back to off
		Station s; for (int i = 0; i < 60; ++i) s.Update(true, Scenes{ { 1 } }, dt);
		CHECK(s.GetVerdict() == Verdict::kSilent);
		CHECK(s.Update(false, Scenes{ { 1 } }, dt) == Verdict::kOff);
		CHECK(s.Update(true, Scenes{ { 1 } }, dt) == Verdict::kGap);
	}
	{  // shared frequencies: grouped by station, unknown ones never match each other
		using Groups = std::vector<std::vector<std::size_t>>;
		CHECK(SharedFrequencies({}).empty());
		CHECK(SharedFrequencies({ 91.0f, 98.0f, std::nullopt, std::nullopt }).empty());
		CHECK(SharedFrequencies({ 91.0f, 91.1f }).empty());
		CHECK((SharedFrequencies({ 91.0f, 98.0f, std::nullopt, 91.0f, 98.0f, 91.001f }) == Groups{ { 0, 3, 5 }, { 1, 4 } }));
	}
	std::printf(failures ? "%d check(s) failed\n" : "all tracker checks passed\n", failures);
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
