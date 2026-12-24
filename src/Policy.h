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
		kRefused,      // stopping this scene would also stop its quest
		kQuestStopped  // the quest went off during the repair; never touched again
	};

	struct RepairInput
	{
		Verdict verdict{ Verdict::kOff };
		bool    tuned{ false };
		bool    active{ false };         // a scene of the station is active
		bool    actionRunning{ false };  // and an action is running in it
		bool    mayBegin{ false };       // no other station is being repaired
		bool    mayStop{ false };        // no active scene stops its quest when it ends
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

			if (step == Step::kNone)
				return TryBegin(a_in, a_rules);

			if (a_in.verdict == Verdict::kOff) {
				leaveAlone = true;
				return Finish(RepairEvent::kQuestStopped);
			}

			// Once stopped, a scene is always started again, even if the player has tuned away.
			if (step == Step::kStopping && !a_in.active) {
				Enter(Step::kStarting);
				return { RepairAction::kStart, RepairEvent::kNone };
			}

			// Nobody hears an untuned station, so there "active" is all that can be asked for.
			if (a_in.active && (a_in.actionRunning || (step == Step::kStarting && !a_in.tuned))) {
				worked = true;
				return Finish(RepairEvent::kWorked);
			}

			if (inStep >= (step == Step::kStopping ? a_rules.stopTimeout : a_rules.startTimeout))
				return Finish(attempts >= a_rules.maxAttempts ? RepairEvent::kGaveUp : RepairEvent::kFailed);
			return {};
		}

		[[nodiscard]] bool        IsBusy() const noexcept { return step != Step::kNone; }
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
			const bool broken = a_in.tuned && (a_in.verdict == Verdict::kStuck || a_in.verdict == Verdict::kSilent);
			if (!broken || !a_in.mayBegin || leaveAlone || attempts >= a_rules.maxAttempts)
				return {};
			if (attempts > 0 && sinceAttempt < (attempts == 1 ? a_rules.secondWait : a_rules.laterWait))
				return {};
			if (a_in.active && !a_in.mayStop) {
				leaveAlone = true;
				return { RepairAction::kNone, RepairEvent::kRefused };
			}

			++attempts;
			worked = false;
			sinceAttempt = 0.0;
			Enter(a_in.active ? Step::kStopping : Step::kStarting);
			return { a_in.active ? RepairAction::kStop : RepairAction::kStart, RepairEvent::kBegan };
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
	};
}
