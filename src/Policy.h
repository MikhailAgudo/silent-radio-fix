#pragma once

// Decides when to repair a station, when to retry and when to give up.
// No game types in here, so it can be tested without Fallout 4.

#include "Tracker.h"

#include <cstddef>

namespace SilentRadioFix
{
	struct RepairRules
	{
		std::size_t maxAttempts = 3;
		double      secondWait = 2.0 * 60.0;   // seconds between the first attempt and the second
		double      laterWait = 10.0 * 60.0;   // seconds before the third attempt and any after it
		double      stopTimeout = 10.0;        // seconds for the scene to stop
		double      startTimeout = 20.0;       // seconds to start playing; by hand, Atomic Radio needed about 6
		double      forgetAfter = 10.0 * 60.0; // seconds after a repair that worked before it stops counting
	};

	enum class RepairAction
	{
		kNone,
		kStop,
		kStart
	};

	enum class RepairEvent
	{
		kNone,
		kBegan,
		kWorked,
		kFailed,
		kGaveUp,       // that was the last attempt
		kRefused,      // stopping this scene would also stop its quest; never touched
		kQuestStopped, // the quest went off during the repair; never touched again
		kSceneGone     // the game removed the scene during the repair
	};

	struct RepairInput
	{
		Verdict verdict{ Verdict::kOff };
		bool    tuned{ false };
		bool    targetGone{ false };    // the scene being repaired no longer exists
		bool    targetActive{ false };  // the scene being repaired is active
		bool    successor{ false };     // a scene that was not active when the repair began is active now
		bool    playing{ false };       // an action is running in any active scene of the station
		bool    mayBegin{ false };      // there is a scene to restart, and nothing else is in the way
		bool    mayStop{ false };       // the scene does not stop its quest when it ends
		bool    mayStart{ false };      // the station is meant to go on forever, so silence is a fault
	};

	struct RepairOutput
	{
		RepairAction action{ RepairAction::kNone };
		RepairEvent  event{ RepairEvent::kNone };
	};

	class Repair
	{
	public:
		// Call once per sample, with unpaused time only. The caller carries out the returned action.
		RepairOutput Update(const RepairInput& a_in, double a_dt, const RepairRules& a_rules = {})
		{
			sinceAttempt += a_dt;
			inStep += a_dt;

			if (step == Step::kNone) {
				if (!a_in.targetGone)
					return TryBegin(a_in, a_rules);
				unfinished = false;  // the next sample picks another scene, if there is one
				return {};
			}

			if (a_in.verdict == Verdict::kOff) {
				leaveAlone = true;
				return Finish(RepairEvent::kQuestStopped);
			}

			if (a_in.targetGone) {
				unfinished = false;
				return Finish(RepairEvent::kSceneGone);
			}

			// Nobody hears an untuned station, so there "active" is all that can be asked for.
			const bool started = step == Step::kStarting && (a_in.targetActive || a_in.successor);
			if (a_in.playing || (started && !a_in.tuned)) {
				worked = true;
				unfinished = false;
				return Finish(RepairEvent::kWorked);
			}

			// Once stopped, a scene is always started again, even if the player has tuned away.
			// The exception is a station that moved on to another scene by itself.
			if (step == Step::kStopping && !a_in.targetActive) {
				unfinished = true;
				Enter(Step::kStarting);
				return { a_in.successor ? RepairAction::kNone : RepairAction::kStart, RepairEvent::kNone };
			}

			if (inStep >= (step == Step::kStopping ? a_rules.stopTimeout : a_rules.startTimeout))
				return Finish(attempts >= a_rules.maxAttempts ? RepairEvent::kGaveUp : RepairEvent::kFailed);
			return {};
		}

		[[nodiscard]] bool        IsBusy() const noexcept { return step != Step::kNone; }
		[[nodiscard]] bool        IsUnfinished() const noexcept { return unfinished; }
		[[nodiscard]] std::size_t Attempts() const noexcept { return attempts; }

	private:
		enum class Step
		{
			kNone,
			kStopping,
			kStarting
		};

		RepairOutput TryBegin(const RepairInput& a_in, const RepairRules& a_rules)
		{
			if (worked && sinceAttempt >= a_rules.forgetAfter) {
				worked = false;
				attempts = 0;
			}

			// Only what the player is listening to is repaired; other stations stall without being broken.
			// A silent station may have finished on purpose, unless an earlier attempt is what stopped it.
			const bool silent = a_in.verdict == Verdict::kSilent && (a_in.mayStart || unfinished);
			const bool broken = a_in.tuned && (a_in.verdict == Verdict::kStuck || silent);
			if (!broken || !a_in.mayBegin || leaveAlone || attempts >= a_rules.maxAttempts)
				return {};
			if (attempts > 0 && sinceAttempt < (attempts == 1 ? a_rules.secondWait : a_rules.laterWait))
				return {};
			if (a_in.targetActive && !a_in.mayStop) {
				leaveAlone = true;
				return { RepairAction::kNone, RepairEvent::kRefused };
			}

			++attempts;
			worked = false;
			sinceAttempt = 0.0;
			Enter(a_in.targetActive ? Step::kStopping : Step::kStarting);
			return { a_in.targetActive ? RepairAction::kStop : RepairAction::kStart, RepairEvent::kBegan };
		}

		void Enter(Step a_step) noexcept
		{
			step = a_step;
			inStep = 0.0;
		}

		RepairOutput Finish(RepairEvent a_event) noexcept
		{
			Enter(Step::kNone);
			return { RepairAction::kNone, a_event };
		}

		Step        step{ Step::kNone };
		std::size_t attempts{ 0 };
		double      sinceAttempt{ 0.0 };
		double      inStep{ 0.0 };
		bool        worked{ false };
		bool        leaveAlone{ false };
		bool        unfinished{ false };  // a repair stopped the scene and it has not played since
	};
}
