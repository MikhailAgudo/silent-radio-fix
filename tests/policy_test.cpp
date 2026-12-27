#include "../src/Policy.h"
#include "check.h"

#include <vector>

using namespace SilentRadioFix;
using A = RepairAction;
using E = RepairEvent;

constexpr double dt = 2.0;

static RepairInput In(Verdict a_verdict, bool a_active, bool a_running, bool a_tuned = true)
{
	return { .verdict = a_verdict, .tuned = a_tuned, .targetActive = a_active, .playing = a_active && a_running, .mayBegin = true, .mayStop = true, .mayStart = true };
}

static bool Is(const RepairOutput& a_out, A a_action, E a_event) { return a_out.action == a_action && a_out.event == a_event; }

static const auto stuck = In(Verdict::kStuck, true, false);
static const auto stopped = In(Verdict::kGap, false, false);
static const auto waking = In(Verdict::kAlive, true, false);
static const auto playing = In(Verdict::kAlive, true, true);

int main()
{
	{  // the repair that worked by hand: stop, start, a few seconds at phase 0, then playing
		Repair r;
		CHECK(Is(r.Update(stuck, dt), A::kStop, E::kBegan)); CHECK(r.IsBusy());
		CHECK(Is(r.Update(stopped, dt), A::kStart, E::kNone));
		for (int i = 0; i < 3; ++i) CHECK(Is(r.Update(waking, dt), A::kNone, E::kNone));
		CHECK(Is(r.Update(playing, dt), A::kNone, E::kWorked)); CHECK(!r.IsBusy());
		bool quiet = true;
		for (int i = 0; i < 5000; ++i) quiet &= Is(r.Update(playing, dt), A::kNone, E::kNone);
		CHECK(quiet);
	}
	{  // silent: nothing to stop, so only a start
		Repair r;
		CHECK(Is(r.Update(In(Verdict::kSilent, false, false), dt), A::kStart, E::kBegan));
		CHECK(Is(r.Update(playing, dt), A::kNone, E::kWorked));
	}
	{  // a broadcast that may have ended on purpose is not started
		auto ended = In(Verdict::kSilent, false, false); ended.mayStart = false; Repair r; bool quiet = true;
		for (int i = 0; i < 1000; ++i) quiet &= Is(r.Update(ended, dt), A::kNone, E::kNone);
		CHECK(quiet);
	}
	{  // but one that an earlier attempt stopped is
		auto ended = In(Verdict::kSilent, false, false); ended.mayStart = false; Repair r;
		r.Update(stuck, dt);
		CHECK(r.Update(stopped, dt).action == A::kStart); CHECK(r.IsUnfinished());
		while (r.IsBusy()) r.Update(stopped, dt);
		int n = 0; while (r.Update(ended, dt).action != A::kStart && n < 1000) ++n;
		CHECK(n < 60);
		r.Update(playing, dt); CHECK(!r.IsUnfinished());
	}
	{  // the station moves on to its next scene by itself: do not start the old one on top of it
		auto next = stopped; next.successor = true; Repair r; r.Update(stuck, dt);
		CHECK(Is(r.Update(next, dt), A::kNone, E::kNone));
		next.playing = true;
		CHECK(Is(r.Update(next, dt), A::kNone, E::kWorked));
	}
	{  // healthy, off, idle, waiting, racing, frozen or untuned stations are never touched
		for (const auto v : { Verdict::kOff, Verdict::kAlive, Verdict::kGap, Verdict::kIdle, Verdict::kFrozen, Verdict::kRacing }) {
			Repair r; bool quiet = true;
			for (int i = 0; i < 1000; ++i) quiet &= Is(r.Update(In(v, true, false), dt), A::kNone, E::kNone);
			CHECK(quiet);
		}
		for (const auto v : { Verdict::kStuck, Verdict::kSilent }) {
			Repair r;
			CHECK(Is(r.Update(In(v, true, false, false), dt), A::kNone, E::kNone));
		}
	}
	{  // every repair fails: exactly 3 tries, 2 and 10 minutes apart, then none
		Repair r; std::vector<double> begins; int failed = 0, gaveUp = 0;
		for (int i = 0; i < 10000; ++i) {
			const auto out = r.Update(stuck, dt);
			if (out.event == E::kBegan) begins.push_back(i * dt);
			failed += out.event == E::kFailed;
			gaveUp += out.event == E::kGaveUp;
			CHECK(out.action != A::kStart);  // it never stopped, so it is never started
		}
		CHECK(begins.size() == 3 && begins[1] - begins[0] == 120.0 && begins[2] - begins[1] == 600.0);
		CHECK(failed == 2); CHECK(gaveUp == 1);
	}
	{  // stopped but never plays again: counts as a failure after the start timeout
		Repair r; r.Update(stuck, dt); r.Update(stopped, dt);
		int n = 1; while (r.Update(waking, dt).event != E::kFailed && n < 100) ++n;
		CHECK(n == 10);
	}
	{  // tuning away in the middle still starts what was stopped
		Repair r; r.Update(stuck, dt);
		CHECK(Is(r.Update(In(Verdict::kGap, false, false, false), dt), A::kStart, E::kNone));
		CHECK(Is(r.Update(In(Verdict::kAlive, true, false, false), dt), A::kNone, E::kWorked));
	}
	{  // the quest goes off in the middle: hands off for good
		Repair r; r.Update(stuck, dt);
		CHECK(Is(r.Update(In(Verdict::kOff, false, false), dt), A::kNone, E::kQuestStopped));
		bool quiet = true;
		for (int i = 0; i < 1000; ++i) quiet &= Is(r.Update(stuck, dt), A::kNone, E::kNone);
		CHECK(quiet);
	}
	{  // the game removes the scene in the middle: no command is sent for it, whichever step it was in
		auto gone = stopped; gone.targetGone = true;
		Repair stopping; stopping.Update(stuck, dt);
		CHECK(Is(stopping.Update(gone, dt), A::kNone, E::kSceneGone)); CHECK(!stopping.IsBusy()); CHECK(!stopping.IsUnfinished());
		Repair starting; starting.Update(stuck, dt); starting.Update(stopped, dt);
		CHECK(Is(starting.Update(gone, dt), A::kNone, E::kSceneGone)); CHECK(!starting.IsBusy()); CHECK(!starting.IsUnfinished());
	}
	{  // it goes together with its quest: hands off for good
		auto off = In(Verdict::kOff, false, false); off.targetGone = true; Repair r; r.Update(stuck, dt);
		CHECK(Is(r.Update(off, dt), A::kNone, E::kQuestStopped)); CHECK(Is(r.Update(stuck, dt), A::kNone, E::kNone));
	}
	{  // it goes after an attempt that stopped it but failed: that attempt no longer counts as unfinished
		Repair r; r.Update(stuck, dt); while (r.IsBusy()) r.Update(stopped, dt);
		CHECK(r.IsUnfinished());
		auto gone = In(Verdict::kSilent, false, false); gone.targetGone = true;
		bool quiet = true; for (int i = 0; i < 1000; ++i) quiet &= Is(r.Update(gone, dt), A::kNone, E::kNone);
		CHECK(quiet); CHECK(!r.IsUnfinished());
	}
	{  // a scene that would take its quest down with it is refused, once
		auto risky = stuck; risky.mayStop = false; Repair r;
		CHECK(Is(r.Update(risky, dt), A::kNone, E::kRefused));
		CHECK(Is(r.Update(risky, dt), A::kNone, E::kNone)); CHECK(r.Attempts() == 0);
	}
	{  // waits its turn while another station is being repaired
		auto second = stuck; second.mayBegin = false; Repair r;
		CHECK(Is(r.Update(second, dt), A::kNone, E::kNone));
		CHECK(Is(r.Update(stuck, dt), A::kStop, E::kBegan));
	}
	{  // works, but gets stuck again hours later, over and over: each time is a fresh start
		Repair r; int began = 0;
		for (int round = 0; round < 10; ++round) {
			began += r.Update(stuck, dt).event == E::kBegan;
			r.Update(stopped, dt); r.Update(playing, dt);
			for (int i = 0; i < 400; ++i) r.Update(playing, dt);
		}
		CHECK(began == 10);
	}
	{  // works, but gets stuck again at once: still limited to 3 tries in a row
		Repair r; int began = 0;
		for (int i = 0; i < 360; ++i) {  // 12 minutes
			const auto out = r.Update(stuck, dt);
			if (out.event == E::kBegan) { ++began; r.Update(stopped, dt); r.Update(playing, dt); }
		}
		CHECK(began == 3);
	}
	{  // MaxAttempts=0 never repairs
		Repair r; CHECK(Is(r.Update(stuck, dt, { .maxAttempts = 0 }), A::kNone, E::kNone));
	}
	return Report("policy");
}
