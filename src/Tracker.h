#pragma once

// Pure decision logic. No game types in here, so it can be tested without Fallout 4.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string_view>
#include <vector>

namespace SilentRadioFix
{
	struct Limits
	{
		double      quietGrace = 60.0;          // seconds of "nothing playing" before a station counts as silent
		double      stuckAfter = 11.0;          // seconds a station may sit still with no action running after tuning in; a restart can take 6
		double      stuckAfterPlaying = 30.0;   // the same for a station that has played since tuning in; the logs show a break of 10
		double      frozenAfter = 45.0 * 60.0;  // seconds on one track before it looks stuck (radio shows can be long)
		double      raceWindow = 60.0;          // seconds looked at when checking for track-skipping
		std::size_t raceChanges = 20;           // changes inside that window that count as racing
	};

	enum class Verdict
	{
		kOff,     // owning quest is not running: silent on purpose, leave alone
		kAlive,   // a broadcast scene is active and moving normally
		kGap,     // nothing active, but only briefly
		kIdle,    // nothing active, and neither heard since the load nor tuned to: may be waiting for its cue
		kSilent,  // nothing active for longer than the grace period, on a station that was heard or is tuned to
		kStuck,   // tuned to and marked active, but no action is running and the scene does not move
		kFrozen,  // tuned to and active, but has not moved on for a very long time
		kRacing   // tuned to and active, but skipping through tracks far too fast
	};

	[[nodiscard]] constexpr std::string_view ToString(Verdict a_verdict) noexcept
	{
		switch (a_verdict) {
			case Verdict::kOff:
				return "OFF";
			case Verdict::kAlive:
				return "ALIVE";
			case Verdict::kGap:
				return "GAP";
			case Verdict::kIdle:
				return "IDLE";
			case Verdict::kSilent:
				return "SILENT";
			case Verdict::kStuck:
				return "STUCK";
			case Verdict::kFrozen:
				return "FROZEN?";
			case Verdict::kRacing:
				return "RACING?";
		}
		return "?";
	}

	// The game keeps other bits in the same byte as an action's status. The logs show playing songs
	// with a status of 0x95 or 0x9D, so only the lowest two bits count: 0 stopped, 1 running, 2 complete.
	[[nodiscard]] constexpr std::uint8_t ActionStatus(std::uint8_t a_raw) noexcept
	{
		return static_cast<std::uint8_t>(a_raw & 0x3);
	}

	[[nodiscard]] constexpr bool IsActionRunning(std::uint8_t a_raw) noexcept
	{
		return ActionStatus(a_raw) == 1;
	}

	[[nodiscard]] inline bool SameFrequency(float a_left, float a_right) noexcept
	{
		return std::abs(a_left - a_right) < 0.005f;
	}

	// Groups the positions of stations that share a frequency. Stations without one are skipped.
	[[nodiscard]] inline std::vector<std::vector<std::size_t>> SharedFrequencies(const std::vector<std::optional<float>>& a_frequencies)
	{
		std::vector<std::vector<std::size_t>> groups;
		for (std::size_t i = 0; i < a_frequencies.size(); ++i) {
			if (!a_frequencies[i])
				continue;
			const auto match = std::ranges::find_if(groups, [&](const auto& a_group) {
				return SameFrequency(*a_frequencies[a_group.front()], *a_frequencies[i]);
			});
			if (match != groups.end())
				match->push_back(i);
			else
				groups.push_back({ i });
		}
		std::erase_if(groups, [](const auto& a_group) { return a_group.size() < 2; });
		return groups;
	}

	struct FrequencyGroup
	{
		std::optional<float>     frequency;
		std::vector<std::size_t> members;
	};

	// Splits the scenes of one quest into stations. Scenes without a frequency belong to the only
	// station there is; with several stations there is no telling which, so they stay on their own.
	[[nodiscard]] inline std::vector<FrequencyGroup> SplitByFrequency(const std::vector<std::optional<float>>& a_frequencies)
	{
		std::vector<FrequencyGroup> groups;
		std::vector<std::size_t>    unknown;
		for (std::size_t i = 0; i < a_frequencies.size(); ++i) {
			if (!a_frequencies[i]) {
				unknown.push_back(i);
				continue;
			}
			const auto match = std::ranges::find_if(groups, [&](const auto& a_group) { return SameFrequency(*a_group.frequency, *a_frequencies[i]); });
			if (match != groups.end())
				match->members.push_back(i);
			else
				groups.push_back({ a_frequencies[i], { i } });
		}
		if (unknown.empty())
			return groups;
		if (groups.size() == 1) {
			groups.front().members.insert(groups.front().members.end(), unknown.begin(), unknown.end());
			std::ranges::sort(groups.front().members);
		} else {
			groups.push_back({ std::nullopt, std::move(unknown) });
		}
		return groups;
	}

	struct SceneState
	{
		std::uint32_t id{ 0 };
		bool          active{ false };
		std::uint32_t phase{ 0 };
		bool          beginsWithQuest{ false };
		bool          actionRunning{ false };
		bool          radio{ true };  // broadcast by the radio, as opposed to ordinary dialogue in the same quest
		bool          repeats{ false };
		bool          stopsQuest{ false };  // its quest stops when it ends
		std::uint32_t phases{ 0 };
	};

	class Station
	{
	public:
		Verdict Update(bool a_questRunning, bool a_tuned, const std::vector<SceneState>& a_scenes, double a_dt, const Limits& a_limits = {})
		{
			clock += a_dt;

			// Stations nobody listens to skip and stall in ways that are normal for them, so what
			// happened before tuning in says nothing about what the player hears.
			const bool justTuned = a_tuned != tuned;
			if (justTuned) {
				tuned = a_tuned;
				tunedFor = 0.0;
				stillFor = 0.0;
				unchangedFor = 0.0;
				played = false;
				changes.clear();
			} else {
				tunedFor += a_dt;
			}

			if (!a_questRunning) {
				ResetTimers();
				signature.clear();
				return verdict = Verdict::kOff;
			}

			bool                       actionRunning = false;
			std::vector<std::uint64_t> now;
			for (const auto& scene : a_scenes) {
				if (scene.active) {
					now.push_back((static_cast<std::uint64_t>(scene.id) << 32) | scene.phase);
					lastActive = scene.id;
					actionRunning = actionRunning || scene.actionRunning;
				}
			}
			std::ranges::sort(now);

			if (now.empty()) {
				signature.clear();
				changes.clear();
				unchangedFor = 0.0;
				stillFor = 0.0;
				quietFor += a_dt;
				// The game may start a station by itself when the player tunes in, so give it a moment.
				if (quietFor < a_limits.quietGrace || (tuned && tunedFor < a_limits.stuckAfter))
					return verdict = Verdict::kGap;
				return verdict = lastActive || tuned ? Verdict::kSilent : Verdict::kIdle;
			}

			quietFor = 0.0;
			played = played || (tuned && actionRunning);
			stillFor = tuned && !justTuned && !actionRunning && now == signature ? stillFor + a_dt : 0.0;
			if (now != signature) {
				if (!signature.empty())
					changes.push_back(clock);
				signature = std::move(now);
				unchangedFor = 0.0;
			} else {
				unchangedFor += a_dt;
			}

			while (!changes.empty() && clock - changes.front() > a_limits.raceWindow)
				changes.pop_front();

			if (!tuned)
				return verdict = Verdict::kAlive;

			if (stillFor >= (played ? a_limits.stuckAfterPlaying : a_limits.stuckAfter))
				return verdict = Verdict::kStuck;

			// Once racing, stay racing until it clearly calms down, so the log does not flicker.
			const auto raceLimit = verdict == Verdict::kRacing ? a_limits.raceChanges / 2 : a_limits.raceChanges;
			if (changes.size() >= raceLimit)
				return verdict = Verdict::kRacing;

			return verdict = unchangedFor >= a_limits.frozenAfter ? Verdict::kFrozen : Verdict::kAlive;
		}

		// Which scene to restart. While something is active, that is the stuck scene itself. Otherwise
		// it is the one that starts with the quest, which is what brings Diamond City Radio back,
		// else the last one heard, else the first one found. Only radio scenes are ever chosen.
		[[nodiscard]] std::optional<std::uint32_t> RestartCandidate(const std::vector<SceneState>& a_scenes) const
		{
			std::optional<std::uint32_t> active, begins, last, first;
			bool                         anyActive = false;
			for (const auto& scene : a_scenes) {
				anyActive = anyActive || scene.active;
				if (!scene.radio)
					continue;
				if (scene.active)
					active = scene.id;
				if (scene.beginsWithQuest && !begins)
					begins = scene.id;
				if (scene.id == lastActive)
					last = scene.id;
				if (!first)
					first = scene.id;
			}
			if (anyActive)
				return active;
			return begins ? begins : last ? last : first;
		}

		[[nodiscard]] bool    WasHeard() const noexcept { return lastActive.has_value(); }
		[[nodiscard]] double  QuietFor() const noexcept { return quietFor; }
		[[nodiscard]] double  StillFor() const noexcept { return stillFor; }
		[[nodiscard]] bool    IsTuned() const noexcept { return tuned; }
		[[nodiscard]] double  UnchangedFor() const noexcept { return unchangedFor; }
		[[nodiscard]] Verdict GetVerdict() const noexcept { return verdict; }

	private:
		void ResetTimers()
		{
			quietFor = 0.0;
			unchangedFor = 0.0;
			stillFor = 0.0;
			changes.clear();
		}

		Verdict                      verdict{ Verdict::kOff };
		double                       clock{ 0.0 };
		double                       quietFor{ 0.0 };
		double                       unchangedFor{ 0.0 };
		double                       stillFor{ 0.0 };
		double                       tunedFor{ 0.0 };
		bool                         tuned{ false };
		bool                         played{ false };  // an action has run since tuning in
		std::deque<double>           changes;
		std::vector<std::uint64_t>   signature;
		std::optional<std::uint32_t> lastActive;
	};
}
