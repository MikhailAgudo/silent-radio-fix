#include "../src/Tracker.h"
#include "check.h"

using namespace SilentRadioFix;

int main()
{
	const double dt = 2.0;
	using Scenes = std::vector<SceneState>;

	{  // quest stopped = off, never silent
		Station s; Verdict v{};
		for (int i = 0; i < 500; ++i) v = s.Update(false, false, Scenes{ { 1, false, 0, true } }, dt);
		CHECK(v == Verdict::kOff);
	}
	{  // healthy: one phase change every ~3 minutes for 3 hours
		Station s; bool ok = true;
		for (int i = 0; i < 5400; ++i) ok &= s.Update(true, false, Scenes{ { 1, true, std::uint32_t(i / 90), true } }, dt) == Verdict::kAlive;
		CHECK(ok);
	}
	{  // short gap between chained scenes is tolerated, then the station carries on
		Station s; s.Update(true, false, Scenes{ { 1, true, 0, true }, { 2, false, 0, false } }, dt);
		for (int i = 0; i < 10; ++i) CHECK(s.Update(true, false, Scenes{ { 1, false, 0, true }, { 2, false, 0, false } }, dt) == Verdict::kGap);
		CHECK(s.Update(true, false, Scenes{ { 1, false, 0, true }, { 2, true, 0, false } }, dt) == Verdict::kAlive);
		CHECK(s.QuietFor() == 0.0);
	}
	{  // dies mid-session: silent at 60s, restart candidate is the scene that starts with the quest
		Station s; const Scenes dead{ { 1, false, 0, true }, { 2, false, 0, false } };
		s.Update(true, false, Scenes{ { 1, false, 0, true }, { 2, true, 3, false } }, dt);
		int n = 0; while (s.Update(true, false, dead, dt) != Verdict::kSilent) ++n;
		CHECK(n == 29); CHECK(s.WasHeard()); CHECK(s.RestartCandidate(dead) == 1u);
		CHECK(s.RestartCandidate(Scenes{ { 1 }, { 2 } }) == 2u);  // no such scene: the last one heard
	}
	{  // never heard and not tuned to: may be waiting for the story, so only idle
		Station s; const Scenes dead{ { 5, false, 0, false } };
		Verdict v{}; for (int i = 0; i < 300; ++i) v = s.Update(true, false, dead, dt);
		CHECK(v == Verdict::kIdle); CHECK(!s.WasHeard());
		int n = 0; while (s.Update(true, true, dead, dt) != Verdict::kSilent) ++n;
		CHECK(n == 6);  // on tuning in, the game gets a moment to start it by itself
		CHECK(s.QuietFor() > 600.0);
		CHECK(s.Update(true, false, dead, dt) == Verdict::kIdle);
	}
	{  // stuck, as logged for Classical Radio: active at phase 22, no action running
		Station s; const Scenes stuck{ { 0x31C1B, true, 22, true, false } };
		Verdict v{}; for (int i = 0; i < 300; ++i) v = s.Update(true, false, stuck, dt);
		CHECK(v == Verdict::kAlive);  // untuned stations may stall without being broken
		int n = 0; while (s.Update(true, true, stuck, dt) != Verdict::kStuck) ++n;
		CHECK(n == 6);  // the first sample only starts the count
		CHECK(s.RestartCandidate(stuck) == 0x31C1Bu);
		CHECK(s.Update(true, true, Scenes{ { 0x31C1B, true, 0, true, true } }, dt) == Verdict::kAlive);
	}
	{  // the second in-game log: only 7 samples of Classical Radio before the Pip-Boy paused the game again
		Station s; const Scenes stuck{ { 0x31C1B, true, 22, true, false } };
		s.Update(true, false, stuck, 1.999);
		Verdict v{}; for (int i = 0; i < 7; ++i) v = s.Update(true, true, stuck, 1.999);
		CHECK(v == Verdict::kStuck);
	}
	{  // Atomic Radio after a restart by hand: 6 seconds at phase 0 with nothing running, then playing
		Station s; s.Update(true, true, Scenes{ { 0x1A000801, false, 0, true } }, dt); bool ok = true;
		for (int i = 0; i < 4; ++i) ok &= s.Update(true, true, Scenes{ { 0x1A000801, true, 0, true, false } }, dt) == Verdict::kAlive;
		CHECK(ok);
	}
	{  // tuned and playing one long track: an action is running, so never stuck
		Station s; bool ok = true;
		for (int i = 0; i < 900; ++i) ok &= s.Update(true, true, Scenes{ { 1, true, 4, true, true } }, dt) == Verdict::kAlive;
		CHECK(ok);
	}
	{  // tuned with brief breaks between actions: not stuck
		Station s; bool ok = true;
		for (int i = 0; i < 900; ++i) ok &= s.Update(true, true, Scenes{ { 1, true, std::uint32_t(i / 10), true, i % 10 > 4 } }, dt) == Verdict::kAlive;
		CHECK(ok);
	}
	{  // the raw status bytes from the logs; every one that was sounding has 1 in its lowest two bits
		for (const int raw : { 0x01, 0x95, 0x9D }) CHECK(IsActionRunning(std::uint8_t(raw)));
		for (const int raw : { 0x00, 0x02, 0x04, 0x0A, 0x18, 0x22, 0x64, 0x9C, 0xE0, 0xF6 }) CHECK(!IsActionRunning(std::uint8_t(raw)));
	}
	{  // Diamond City Radio, 26 December: a song with status 0x95 was cut off after 12 seconds
		Station s; s.Update(true, true, Scenes{ { 0x304F0, true, 24, true, IsActionRunning(0x01) } }, dt); bool ok = true;
		for (int i = 0; i < 90; ++i) ok &= s.Update(true, true, Scenes{ { 0x144F6A, true, 8, true, IsActionRunning(0x95) } }, dt) == Verdict::kAlive;
		CHECK(ok);
	}
	{  // a station that has played since tuning in may pause for longer, but not forever
		Station s; const Scenes still{ { 0x87768, true, 41, true, false } };
		s.Update(true, true, Scenes{ { 0x87768, true, 40, true, true } }, dt);
		s.Update(true, true, Scenes{ { 0x87768, true, 40, true, true } }, dt);
		int n = 0; while (s.Update(true, true, still, dt) != Verdict::kStuck) ++n;
		CHECK(n == 15);
		s.Update(true, false, still, dt);  // tuning away and back starts over with the short limit
		n = 0; while (s.Update(true, true, still, dt) != Verdict::kStuck) ++n;
		CHECK(n == 6);
	}
	{  // the game starts a quiet station by itself a few seconds after tuning in: never called silent
		Station s; const Scenes dead{ { 1, false, 0, true } };
		for (int i = 0; i < 300; ++i) s.Update(true, false, dead, dt);
		bool ok = true; for (int i = 0; i < 5; ++i) ok &= s.Update(true, true, dead, dt) == Verdict::kGap;
		CHECK(ok); CHECK(s.Update(true, true, Scenes{ { 1, true, 0, true, true } }, dt) == Verdict::kAlive);
	}
	{  // skipping or sitting still while nobody listens is normal, and forgotten on tuning in
		Station s; bool ok = true; std::uint32_t p = 0;
		for (int i = 0; i < 40; ++i) ok &= s.Update(true, false, Scenes{ { 1, true, ++p, true } }, dt) == Verdict::kAlive;
		for (int i = 0; i < 1800; ++i) ok &= s.Update(true, false, Scenes{ { 1, true, p, true } }, dt) == Verdict::kAlive;
		CHECK(ok);
		CHECK(s.Update(true, true, Scenes{ { 1, true, p, true, true } }, dt) == Verdict::kAlive);
	}
	{  // tuned to a station that is inactive when the save loads
		Station s; const Scenes dead{ { 5, false, 0, false }, { 7, false, 0, true } };
		Verdict v{}; for (int i = 0; i < 30; ++i) v = s.Update(true, true, dead, dt);
		CHECK(v == Verdict::kSilent); CHECK(!s.WasHeard()); CHECK(s.RestartCandidate(dead) == 7u);
		CHECK(Station{}.RestartCandidate(Scenes{ { 5 }, { 6 } }) == 5u); CHECK(!Station{}.RestartCandidate({}));
	}
	{  // racing: a new track about every second, then it recovers without flicker
		Station s; Verdict v{}; std::uint32_t p = 0;
		for (int i = 0; i < 40; ++i) v = s.Update(true, true, Scenes{ { 1, true, p += 2, true, true } }, dt);
		CHECK(v == Verdict::kRacing);
		int flips = 0; Verdict last = v;
		for (int i = 0; i < 60; ++i) { v = s.Update(true, true, Scenes{ { 1, true, p, true, true } }, dt); flips += v != last; last = v; }
		CHECK(v == Verdict::kAlive); CHECK(flips == 1);
	}
	{  // short host lines every 5s must not count as racing
		Station s; bool ok = true;
		for (int i = 0; i < 900; ++i) ok &= s.Update(true, true, Scenes{ { 1, true, std::uint32_t(i * 2 / 5), true, true } }, dt) == Verdict::kAlive;
		CHECK(ok);
	}
	{  // stuck on one track: fine at 40 min, flagged past 45
		Station s; Verdict v{};
		for (int i = 0; i < 1200; ++i) v = s.Update(true, true, Scenes{ { 1, true, 4, true, true } }, dt);
		CHECK(v == Verdict::kAlive);
		for (int i = 0; i < 200; ++i) v = s.Update(true, true, Scenes{ { 1, true, 4, true, true } }, dt);
		CHECK(v == Verdict::kFrozen);
	}
	{  // story shuts a station down after it was silent: goes back to off
		Station s; for (int i = 0; i < 60; ++i) s.Update(true, true, Scenes{ { 1 } }, dt);
		CHECK(s.GetVerdict() == Verdict::kSilent);
		CHECK(s.Update(false, false, Scenes{ { 1 } }, dt) == Verdict::kOff);
		CHECK(s.Update(true, true, Scenes{ { 1 } }, dt) == Verdict::kGap);
	}
	{  // the game removes the scene that was playing: the rest carry on, and the missing one is never picked
		Station s; s.Update(true, true, Scenes{ { 1, false, 0, false }, { 2, true, 3, false, true } }, dt);
		const Scenes rest{ { 1, false, 0, false } };
		CHECK(s.Update(true, true, rest, dt) == Verdict::kGap); CHECK(s.RestartCandidate(rest) == 1u);
		CHECK(s.Update(true, true, Scenes{ { 1, true, 0, false, true } }, dt) == Verdict::kAlive);
	}
	{  // the only scene goes, as at the Nuclear Option detonator: off, with nothing left to restart
		Station s; s.Update(true, true, Scenes{ { 0x31C1B, true, 15, true, true } }, dt); bool ok = true;
		for (int i = 0; i < 300; ++i) ok &= s.Update(false, true, {}, dt) == Verdict::kOff;
		CHECK(ok); CHECK(!s.RestartCandidate({}));
	}
	{  // while something is active, only that scene is restarted, and never ordinary dialogue
		Station s; const Scenes stuck{ { 1, false, 0, true }, { 2, true, 5, false } };
		s.Update(true, true, stuck, dt);
		CHECK(s.RestartCandidate(stuck) == 2u);
		CHECK(!s.RestartCandidate(Scenes{ { 1, false, 0, true }, { 3, true, 0, false, false, false } }));
		CHECK(s.RestartCandidate(Scenes{ { 3, false, 0, true, false, false }, { 4 } }) == 4u);
	}
	{  // splitting a quest into stations
		using Members = std::vector<std::size_t>;
		CHECK(SplitByFrequency({}).empty());
		const auto one = SplitByFrequency({ std::nullopt, 98.0f, 98.0f, std::nullopt });
		CHECK(one.size() == 1 && one[0].frequency == 98.0f && (one[0].members == Members{ 0, 1, 2, 3 }));
		const auto several = SplitByFrequency({ 86.0f, 87.0f, std::nullopt, 86.0f });
		CHECK(several.size() == 3 && (several[0].members == Members{ 0, 3 }) && (several[1].members == Members{ 1 }));
		CHECK(several.size() == 3 && !several[2].frequency && (several[2].members == Members{ 2 }));
		const auto none = SplitByFrequency({ std::nullopt, std::nullopt });
		CHECK(none.size() == 1 && !none[0].frequency && (none[0].members == Members{ 0, 1 }));
	}
	{  // shared frequencies: grouped by station, unknown ones never match each other
		using Groups = std::vector<std::vector<std::size_t>>;
		CHECK(SharedFrequencies({}).empty());
		CHECK(SharedFrequencies({ 91.0f, 98.0f, std::nullopt, std::nullopt }).empty());
		CHECK(SharedFrequencies({ 91.0f, 91.1f }).empty());
		CHECK((SharedFrequencies({ 91.0f, 98.0f, std::nullopt, 91.0f, 98.0f, 91.001f }) == Groups{ { 0, 3, 5 }, { 1, 4 } }));
	}
	return Report("tracker");
}
