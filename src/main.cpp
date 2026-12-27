// Silent Radio Fix 0.3.2
// Finds every scene-based radio station, watches it, and writes down what it sees.
// It also restarts the station you are tuned to when it is stuck, unless the INI says Mode=log.
// Everything that changes the game is in Repair.cpp.

#include "Policy.h"
#include "Repair.h"
#include "Settings.h"
#include "Tracker.h"

namespace
{
	using Clock = std::chrono::steady_clock;
	using SilentRadioFix::Verdict;

	constexpr auto   kSettingsPath = "Data/F4SE/Plugins/SilentRadioFix.ini";
	constexpr auto   kSamplePeriod = 2s;
	constexpr double kMaxStep = 5.0;            // a pause or load screen never counts as more than this
	constexpr double kSummaryEvery = 10.0 * 60.0;
	constexpr double kTunedRecheck = 10.0;      // a second look at the tuned station shows whether its sound values move

	// The game frees scenes in the middle of a session, for example when the story shuts a station down.
	// So only IDs are kept here, and every read of a scene or quest starts with FindScene or FindQuest.
	struct TrackedScene
	{
		std::uint32_t  id{ 0 };
		std::uintptr_t address{ 0 };  // only compared, to notice when the game frees or rebuilds the scene; never read through
		bool           playerRadioFlag{ false };
		bool           broadcastFlag{ false };
		bool           radioAction{ false };
		bool           transmitter{ false };
	};

	struct TrackedStation
	{
		std::uint32_t                           questID{ 0 };
		std::string                             questName;
		std::vector<TrackedScene>               scenes;
		bool                                    running{ false };  // copied from the game by ReadStation, like the next line
		std::vector<SilentRadioFix::SceneState> now;
		SilentRadioFix::Station                 state;
		SilentRadioFix::Repair                  repair;
		std::uint32_t                           repairScene{ 0 };
		std::set<std::uint32_t>                 activeAtRepair;
		bool                                    mayRepair{ false };
		bool                                    alwaysOn{ false };
		std::string                             label;
		std::optional<float>                    frequency;
		std::optional<Verdict>                  reported;
	};

	SilentRadioFix::Settings    g_settings;
	std::vector<TrackedStation> g_stations;
	std::atomic_uint32_t        g_session{ 0 };  // changes with every load, so late commands can be dropped
	std::atomic_bool            g_sessionActive{ false };
	std::atomic_bool            g_needCensus{ false };
	std::atomic_bool            g_taskPending{ false };
	Clock::time_point           g_lastSample;
	double                      g_playedSeconds{ 0.0 };
	double                      g_nextSummary{ 0.0 };
	float                       g_lastTuned{ -1.0f };
	double                      g_tunedSeconds{ 0.0 };
	std::optional<double>       g_tunedRecheckAt;
	std::string                 g_tunedActivity;
	std::set<std::string>       g_loggedConflicts;

	[[nodiscard]] bool HasFlag(const RE::BGSScene& a_scene, RE::BGSScene::FLAG a_flag) noexcept
	{
		return (a_scene.flags & (1u << static_cast<std::uint32_t>(a_flag))) != 0;
	}

	[[nodiscard]] bool IsActive(const RE::BGSScene& a_scene) noexcept
	{
		return (a_scene.niFlags.flags & static_cast<std::uint32_t>(RE::BGSScene::BOOL_BITS::kActive)) != 0;
	}

	[[nodiscard]] bool IsRunning(const RE::BGSSceneAction& a_action) noexcept
	{
		return SilentRadioFix::IsActionRunning(a_action.status.underlying());
	}

	[[nodiscard]] std::size_t CountRunning(const RE::BGSScene& a_scene) noexcept
	{
		std::size_t count = 0;
		for (const auto* action : a_scene.actions)
			count += action && IsRunning(*action);
		return count;
	}

	[[nodiscard]] bool IsRunning(const RE::TESQuest& a_quest) noexcept
	{
		return (a_quest.data.flags & static_cast<std::uint32_t>(RE::QuestFlag::kEnabled)) != 0;
	}

	[[nodiscard]] const RE::TESQuest* FindQuest(std::uint32_t a_id)
	{
		return RE::TESForm::GetFormByID<RE::TESQuest>(a_id);
	}

	[[nodiscard]] const RE::BGSScene* FindScene(std::uint32_t a_id, const RE::TESQuest& a_quest)
	{
		const auto* scene = RE::TESForm::GetFormByID<RE::BGSScene>(a_id);
		return scene && scene->parentQuest == &a_quest ? scene : nullptr;
	}

	// Reads the class name the compiler stored next to the object. Read-only, no game function involved.
	[[nodiscard]] bool IsRadioAction(const RE::BGSSceneAction* a_action)
	{
		static std::unordered_map<std::uintptr_t, bool> known;

		const auto vtable = *reinterpret_cast<const std::uintptr_t*>(a_action);
		const auto it = known.find(vtable);
		if (it != known.end())
			return it->second;

#ifdef _MSC_VER
		const std::string_view name = typeid(*a_action).raw_name();
#else
		const std::string_view name = typeid(*a_action).name();
#endif
		const bool isRadio = name.find("BGSSceneActionRadio") != std::string_view::npos;
		known.emplace(vtable, isRadio);
		return isRadio;
	}

	[[nodiscard]] std::optional<float> FindTransmitter(const RE::TESQuest& a_quest, const RE::BGSScene& a_scene)
	{
		for (const auto actorID : a_scene.actors) {
			bool known = false;
			for (const auto* alias : a_quest.aliases)
				known = known || (alias && alias->aliasID == actorID);
			if (!known)
				continue;

			const auto ref = a_quest.GetAliasedRef(actorID).get();
			if (!ref || !ref->extraList)
				continue;

			if (const auto* radio = ref->extraList->GetByType<RE::ExtraRadioData>())
				return radio->data.radioStation;
		}
		return std::nullopt;
	}

	[[nodiscard]] std::optional<float> FindFrequency(const RE::TESQuest& a_quest, const std::vector<TrackedScene>& a_scenes)
	{
		for (const auto& entry : a_scenes)
			if (const auto* scene = FindScene(entry.id, a_quest))
				if (const auto frequency = FindTransmitter(a_quest, *scene))
					return frequency;
		return std::nullopt;
	}

	[[nodiscard]] std::string DescribeQuest(const RE::TESQuest& a_quest)
	{
		const auto*       file = a_quest.GetFile(0);
		const std::string plugin = file ? std::string(file->GetFilename()) : "unknown plugin"s;
		const std::string editorID = a_quest.formEditorID.empty() ? "(unnamed quest)"s : std::string(a_quest.formEditorID.c_str());
		return std::format("{} [{} {:08X}]", editorID, plugin, a_quest.GetFormID());
	}

	[[nodiscard]] std::string DescribeStation(const TrackedStation& a_station)
	{
		return a_station.frequency ? std::format("{} @ {:.2f}", a_station.label, *a_station.frequency) : a_station.label;
	}

	// Copies what a sample needs to know, so that everything after it works without game memory.
	void ReadStation(TrackedStation& a_station)
	{
		const auto* quest = FindQuest(a_station.questID);
		const bool  running = quest && IsRunning(*quest);
		std::string gone, moved;

		a_station.now.clear();
		for (auto& entry : a_station.scenes) {
			const auto* scene = quest ? FindScene(entry.id, *quest) : nullptr;
			if (const auto address = reinterpret_cast<std::uintptr_t>(scene); address != entry.address) {
				entry.address = address;
				(scene ? moved : gone) += std::format(" {:08X}", entry.id);
			}
			// The scene behind the 0.3.1 crash was freed as the story shut its station down, and a stopped
			// quest has nothing to play anyway, so its scenes are not read at all.
			if (!scene || !running)
				continue;
			a_station.now.push_back({
				.id = entry.id,
				.active = IsActive(*scene),
				.phase = scene->currentActivePhase,
				.beginsWithQuest = HasFlag(*scene, RE::BGSScene::FLAG::kBeginOnQuestStart),
				.actionRunning = CountRunning(*scene) > 0,
				// The game adds the broadcast flag to some scenes only when it plays them, so look every time.
				.radio = entry.radioAction || HasFlag(*scene, RE::BGSScene::FLAG::kBroadCastScene),
				.repeats = HasFlag(*scene, RE::BGSScene::FLAG::kRepeats),
				.stopsQuest = HasFlag(*scene, RE::BGSScene::FLAG::kStopQuestOnEnd),
				.phases = scene->phases.size(),
			});
		}
		a_station.running = !a_station.now.empty();  // without any scene left there is nothing to play, whatever the quest says

		if (!gone.empty())
			REX::INFO("GONE     {} - no longer in the game, so no longer read:{}", DescribeStation(a_station), gone);
		if (!moved.empty())
			REX::INFO("MOVED    {} - built again by the game and still watched:{}", DescribeStation(a_station), moved);
	}

	// Raw values, plus two independent hints (phases, actions) to check the "active" bit against.
	void LogScene(const RE::BGSScene& a_form, const TrackedScene& a_scene)
	{
		std::size_t phasesActive = 0;
		for (const auto* phase : a_form.phases)
			phasesActive += phase && phase->active;

		const auto actionsRunning = CountRunning(a_form);
		const bool active = IsActive(a_form);
		REX::INFO("      scene {:08X} active={} phase={}/{} phasesActive={} actionsRunning={}/{} state={:08X} flags={:08X} found-by={}{}{}{}{}",
			a_form.GetFormID(), active, a_form.currentActivePhase, a_form.phases.size(), phasesActive, actionsRunning, a_form.actions.size(),
			a_form.niFlags.flags, a_form.flags,
			a_scene.playerRadioFlag ? "P" : "", a_scene.broadcastFlag ? "B" : "", a_scene.radioAction ? "R" : "", a_scene.transmitter ? "T" : "",
			active && actionsRunning == 0 ? "  <-- active, but nothing is running" : "");

		// On stations that played when tuned to, one radio action was running and had a sound ID.
		for (const auto* action : a_form.actions) {
			if (!active || !action || !IsRadioAction(action))
				continue;
			const bool current = action->startPhase <= a_form.currentActivePhase && a_form.currentActivePhase <= action->endPhase;
			if (!current && !IsRunning(*action))
				continue;
			const auto* radio = static_cast<const RE::BGSSceneActionRadio*>(action);
			REX::INFO("        radio action {} status={} raw={:02X} phases={}-{} soundID={:08X} soundDone={} failTimer={:.1f}",
				radio->uniqueID, SilentRadioFix::ActionStatus(radio->status.underlying()), radio->status.underlying(), radio->startPhase, radio->endPhase,
				radio->soundID, radio->soundDone, radio->failTimer);
		}
	}

	// Active scenes are always logged. The rest are too on a small station, unless only one of them (a_only) matters.
	void LogScenes(const TrackedStation& a_station, std::uint32_t a_only = 0)
	{
		const auto* quest = FindQuest(a_station.questID);
		if (!quest || !IsRunning(*quest))
			return;
		for (const auto& entry : a_station.scenes) {
			const auto* scene = FindScene(entry.id, *quest);
			if (scene && (IsActive(*scene) || (a_only ? entry.id == a_only : a_station.scenes.size() <= 6)))
				LogScene(*scene, entry);
		}
	}

	// Two running stations on one frequency can break playback. Each clash is logged once per loaded save.
	void LogSharedFrequencies()
	{
		std::vector<std::optional<float>> frequencies;
		frequencies.reserve(g_stations.size());
		for (const auto& station : g_stations)
			frequencies.push_back(station.running ? station.frequency : std::nullopt);

		for (const auto& group : SilentRadioFix::SharedFrequencies(frequencies)) {
			std::string names;
			for (const auto i : group)
				names += (names.empty() ? "" : ", ") + g_stations[i].label;
			if (g_loggedConflicts.insert(names).second)
				REX::WARN("SHARED   {:.2f} is used by {} running stations: {}", *frequencies[group.front()], group.size(), names);
		}
	}

	// One quest can hold several stations, each with its own transmitter.
	void AddStations(const RE::TESQuest& a_quest, std::vector<TrackedScene> a_scenes)
	{
		// Transmitters can only be looked up while the quest is running.
		std::vector<std::optional<float>> frequencies(a_scenes.size());
		if (IsRunning(a_quest)) {
			for (std::size_t i = 0; i < a_scenes.size(); ++i) {
				if (const auto* scene = FindScene(a_scenes[i].id, a_quest))
					frequencies[i] = FindTransmitter(a_quest, *scene);
				a_scenes[i].transmitter = frequencies[i].has_value();
			}
		}

		const std::string name = a_quest.formEditorID.c_str();
		for (const auto& group : SilentRadioFix::SplitByFrequency(frequencies)) {
			auto& added = g_stations.emplace_back();
			added.questID = a_quest.GetFormID();
			added.questName = name;
			added.label = DescribeQuest(a_quest);
			added.frequency = group.frequency;
			added.mayRepair = SilentRadioFix::MayRepair(g_settings, name);
			added.alwaysOn = SilentRadioFix::Lists(g_settings.alwaysOn, name);
			for (const auto i : group.members)
				added.scenes.push_back(a_scenes[i]);
			ReadStation(added);
		}
	}

	// A quest that was off during the census could not be asked for its transmitters then.
	[[nodiscard]] bool AddLateStations()
	{
		bool found = false;
		for (std::size_t i = 0; i < g_stations.size();) {
			auto&       station = g_stations[i];
			const auto* quest = station.frequency ? nullptr : FindQuest(station.questID);
			if (!quest || !IsRunning(*quest) || !FindFrequency(*quest, station.scenes)) {
				++i;
				continue;
			}
			const auto scenes = std::move(station.scenes);
			g_stations.erase(g_stations.begin() + static_cast<std::ptrdiff_t>(i));
			AddStations(*quest, scenes);
			found = true;
		}
		return found;
	}

	void TakeCensus()
	{
		REX::INFO("---- census ----");
		g_stations.clear();
		g_playedSeconds = 0.0;
		g_nextSummary = kSummaryEvery;
		g_lastTuned = -1.0f;
		g_tunedSeconds = 0.0;
		g_tunedRecheckAt.reset();
		g_tunedActivity.clear();
		g_loggedConflicts.clear();

		REX::INFO("step 1: reading the scene list");
		auto* data = RE::TESDataHandler::GetSingleton();
		if (!data) {
			REX::ERROR("game data is not available; nothing to watch");
			return;
		}

		auto&                                           allScenes = data->GetFormArray<RE::BGSScene>();
		std::unordered_map<RE::TESQuest*, std::size_t> index;
		std::vector<std::pair<RE::TESQuest*, std::vector<TrackedScene>>> found;

		REX::INFO("step 2: checking {} scenes for radio stations", allScenes.size());
		std::size_t freed = 0;
		for (auto* scene : allScenes) {
			if (!scene)
				continue;
			// It is not known if the game also takes a freed scene off this list, so ask the form lookup.
			if (RE::TESForm::GetFormByID(scene->GetFormID()) != scene) {
				++freed;
				continue;
			}
			if (!scene->parentQuest)
				continue;

			auto*        quest = scene->parentQuest;
			TrackedScene entry{ .id = scene->GetFormID(), .address = reinterpret_cast<std::uintptr_t>(scene) };
			entry.playerRadioFlag = HasFlag(*scene, RE::BGSScene::FLAG::kPlayerRadioStation);
			entry.broadcastFlag = HasFlag(*scene, RE::BGSScene::FLAG::kBroadCastScene);
			for (const auto* action : scene->actions)
				entry.radioAction = entry.radioAction || (action && IsRadioAction(action));

			entry.transmitter = IsRunning(*quest) && FindTransmitter(*quest, *scene);

			if (!entry.playerRadioFlag && !entry.broadcastFlag && !entry.radioAction && !entry.transmitter)
				continue;

			const auto [it, isNew] = index.try_emplace(quest, found.size());
			if (isNew)
				found.emplace_back(quest, std::vector<TrackedScene>{});
			found[it->second].second.push_back(entry);
		}
		if (freed > 0)
			REX::WARN("{} entries in the scene list no longer exist and were skipped", freed);
		for (auto& [quest, scenes] : found)
			AddStations(*quest, std::move(scenes));

		std::size_t off = 0;
		std::size_t untransmitted = 0;
		for (const auto& station : g_stations) {
			if (station.running && !station.frequency) {
				++untransmitted;
				REX::INFO("  {} skipped: no transmitter (holotapes and similar)", station.label);
				continue;
			}
			off += !station.running;
			const auto* quest = FindQuest(station.questID);
			REX::INFO("  {} quest={} questFlags={:04X} scenes={}", DescribeStation(station), station.running ? "running" : "OFF", quest ? quest->data.flags : 0, station.scenes.size());
			LogScenes(station);
		}

		REX::INFO("census done: {} stations found, {} of them switched off by the game", g_stations.size() - untransmitted, off);
		if (g_stations.empty())
			REX::WARN("no radio stations found; the detection rules need adjusting");
		LogSharedFrequencies();
	}

	[[nodiscard]] bool IsPlaying(const TrackedStation& a_station)
	{
		return std::ranges::any_of(a_station.now, [](const auto& a_scene) { return a_scene.active && a_scene.actionRunning; });
	}

	// A broadcast that has ended may be finished for good, for example when the story moved on. It is only
	// started again on stations listed as always on, or heard earlier and built from repeating scenes.
	[[nodiscard]] bool IsMeantToPlay(const TrackedStation& a_station)
	{
		return a_station.alwaysOn || (a_station.state.WasHeard() && std::ranges::any_of(a_station.now, [](const auto& a_scene) { return a_scene.repeats; }));
	}

	void LogVerdict(const TrackedStation& a_station, Verdict a_verdict)
	{
		const auto name = DescribeStation(a_station);
		switch (a_verdict) {
			case Verdict::kStuck:
				{
					REX::WARN("STUCK    {} - tuned in and marked as playing, but nothing has run or moved for {:.0f}s", name, a_station.state.StillFor());
					if (const auto target = a_station.state.RestartCandidate(a_station.now); target && !a_station.mayRepair) {
						REX::WARN("         not repaired automatically (scene {:08X}). To try it by hand, type in the console: StopScene {:08X}", *target, *target);
						REX::WARN("         then close the console for a few seconds and type: StartScene {:08X}", *target);
					}
					break;
				}
			case Verdict::kSilent:
				{
					if (!a_station.state.IsTuned()) {
						REX::INFO("SILENT   {} - went quiet with nobody listening", name);
						break;
					}
					const auto target = a_station.state.RestartCandidate(a_station.now);
					REX::WARN("SILENT   {} - quest running, nothing playing for {:.0f}s ({})", name, a_station.state.QuietFor(),
						a_station.state.WasHeard() ? "was playing earlier this session" : "not heard since this save loaded");
					if (target && a_station.mayRepair && !IsMeantToPlay(a_station)) {
						REX::WARN("         not started automatically, because it may have ended on purpose. To try it by hand, type in the console: StartScene {:08X}", *target);
						REX::WARN("         if that is right, add {} to AlwaysOn in SilentRadioFix.ini", a_station.questName);
					} else if (target && !a_station.mayRepair)
						REX::WARN("         not repaired automatically (scene {:08X}). To try it by hand, type in the console: StartScene {:08X}", *target, *target);
					break;
				}
			case Verdict::kFrozen:
				REX::WARN("FROZEN?  {} - no track change for {:.0f} min", name, a_station.state.UnchangedFor() / 60.0);
				break;
			case Verdict::kRacing:
				REX::WARN("RACING?  {} - skipping through tracks while tuned in", name);
				break;
			default:
				REX::INFO("{:<8} {}", SilentRadioFix::ToString(a_verdict), name);
				break;
		}
		if (a_station.state.IsTuned() && a_verdict != Verdict::kOff)
			LogScenes(a_station);
	}

	void RepairStation(TrackedStation& a_station, Verdict a_verdict, double a_step)
	{
		using SilentRadioFix::RepairAction;
		using SilentRadioFix::RepairEvent;

		auto&      repair = a_station.repair;
		const bool wasBusy = repair.IsBusy();
		const auto candidate = a_station.state.RestartCandidate(a_station.now);
		if (!wasBusy && !repair.IsUnfinished())
			a_station.repairScene = candidate.value_or(0);

		SilentRadioFix::RepairInput input{ .verdict = a_verdict, .tuned = a_station.state.IsTuned(), .mayStop = true };
		input.targetGone = std::ranges::any_of(a_station.scenes, [&](const auto& a_scene) { return a_scene.id == a_station.repairScene && a_scene.address == 0; });
		for (const auto& scene : a_station.now) {
			if (scene.id == a_station.repairScene) {
				input.targetActive = scene.active;
				input.mayStop = !scene.stopsQuest;
			}
			input.successor = input.successor || (scene.active && wasBusy && !a_station.activeAtRepair.contains(scene.id));
			input.playing = input.playing || (scene.active && scene.actionRunning);
		}
		input.mayStart = IsMeantToPlay(a_station);

		// One repair at a time, and none while another station is playing on the same frequency.
		input.mayBegin = a_station.repairScene != 0 && std::ranges::none_of(g_stations, [&](const auto& a_other) {
			if (&a_other == &a_station)
				return false;
			return a_other.repair.IsBusy() || (a_other.frequency && SilentRadioFix::SameFrequency(*a_other.frequency, *a_station.frequency) && IsPlaying(a_other));
		});

		const auto out = repair.Update(input, a_step, { .maxAttempts = g_settings.maxAttempts });
		const auto name = DescribeStation(a_station);
		const auto attempt = repair.Attempts();

		if (out.event == RepairEvent::kBegan) {
			a_station.activeAtRepair.clear();
			for (const auto& scene : a_station.now)
				if (scene.active)
					a_station.activeAtRepair.insert(scene.id);
			REX::INFO("REPAIR   {} - attempt {} of {} on scene {:08X}", name, attempt, g_settings.maxAttempts, a_station.repairScene);
		}

		const auto stillValid = [session = g_session.load()]() { return g_sessionActive && g_session == session; };
		if (out.action == RepairAction::kStop)
			SilentRadioFix::SceneCommands::Stop(a_station.repairScene, stillValid);
		else if (out.action == RepairAction::kStart)
			SilentRadioFix::SceneCommands::Start(a_station.repairScene, stillValid);

		switch (out.event) {
			case RepairEvent::kWorked:
				REX::INFO("REPAIRED {} - {}", name, input.playing ? "playing again" : "started again, but you are no longer tuned in");
				break;
			case RepairEvent::kFailed:
				REX::WARN("REPAIR   {} - attempt {} did not work; it will be tried again later", name, attempt);
				break;
			case RepairEvent::kGaveUp:
				REX::WARN("REPAIR   {} - attempt {} did not work; leaving it alone until the next load", name, attempt);
				break;
			case RepairEvent::kRefused:
				REX::WARN("REPAIR   {} - not touched, because stopping this scene would also stop its quest", name);
				break;
			case RepairEvent::kQuestStopped:
				REX::WARN("REPAIR   {} - the game switched it off during the repair; leaving it alone until the next load", name);
				break;
			case RepairEvent::kSceneGone:
				REX::WARN("REPAIR   {} - scene {:08X} no longer exists, so this repair was dropped", name, a_station.repairScene);
				break;
			default:
				return;
		}
		LogScenes(a_station, a_station.repairScene);
	}

	void LogTunedStations(float a_tuned, std::string_view a_word)
	{
		bool matched = false;
		for (const auto& station : g_stations) {
			if (!station.frequency || !SilentRadioFix::SameFrequency(*station.frequency, a_tuned))
				continue;
			matched = true;
			REX::INFO("{:<8} {:.2f} = {} -> {}", a_word, a_tuned, DescribeStation(station), SilentRadioFix::ToString(station.state.GetVerdict()));
			LogScenes(station);
		}
		if (!matched)
			REX::INFO("{:<8} {:.2f}, which matches no station in the census", a_word, a_tuned);
	}

	// 0 means the Pip-Boy radio is off.
	[[nodiscard]] float ReadTunedFrequency()
	{
		static bool firstCall = true;
		if (firstCall)
			REX::INFO("step 3: reading the Pip-Boy radio");

		const float tuned = RE::RadioManager::QPlayerRadioEnabled() ? RE::RadioManager::QCurrentPlayerFreq() : 0.0f;
		if (firstCall) {
			REX::INFO("step 4: all reads worked");
			firstCall = false;
		}
		return tuned;
	}

	// Shows a tuned station starting, stopping or changing track, including after a console command.
	void LogTunedActivity(float a_tuned)
	{
		std::string activity;
		for (const auto& station : g_stations) {
			if (a_tuned <= 0.0f || !station.frequency || !SilentRadioFix::SameFrequency(*station.frequency, a_tuned))
				continue;
			bool any = false;
			for (const auto& scene : station.now) {
				if (!scene.active)
					continue;
				any = true;
				activity += std::format(" [{:08X} phase {}/{} {}]", scene.id, scene.phase, scene.phases, scene.actionRunning ? "running" : "nothing running");
			}
			if (!any)
				activity += std::format(" [{} no active scene]", station.label);
		}
		if (activity == g_tunedActivity)
			return;
		g_tunedActivity = activity;
		if (!activity.empty())
			REX::INFO("NOW      {:.2f}{}", a_tuned, activity);
	}

	void LogTuning(float a_tuned, double a_step)
	{
		if (a_tuned == g_lastTuned) {
			g_tunedSeconds += a_step;
			if (g_tunedRecheckAt && g_playedSeconds >= *g_tunedRecheckAt) {
				g_tunedRecheckAt.reset();
				LogTunedStations(a_tuned, "STILL ON");
			}
			return;
		}
		if (g_lastTuned > 0.0f)
			REX::INFO("LEFT     {:.2f} after {:.0f}s with the game unpaused", g_lastTuned, g_tunedSeconds);
		g_lastTuned = a_tuned;
		g_tunedSeconds = 0.0;
		g_tunedRecheckAt.reset();

		if (a_tuned <= 0.0f) {
			REX::INFO("TUNED    Pip-Boy radio is off");
			return;
		}
		LogTunedStations(a_tuned, "TUNED");
		g_tunedRecheckAt = g_playedSeconds + kTunedRecheck;
	}

	void LogSummary()
	{
		std::map<Verdict, std::vector<const TrackedStation*>> groups;
		for (const auto& station : g_stations)
			if (station.frequency)
				groups[station.state.GetVerdict()].push_back(&station);

		REX::INFO("---- summary after {:.0f} min of play ----", g_playedSeconds / 60.0);
		for (const auto& [verdict, stations] : groups) {
			REX::INFO("  {:<8} {}", SilentRadioFix::ToString(verdict), stations.size());
			if (verdict == Verdict::kOff || verdict == Verdict::kAlive || verdict == Verdict::kIdle)
				continue;
			for (const auto* station : stations)
				REX::INFO("           {}", DescribeStation(*station));
		}
	}

	// Runs in the game's own update queue. The logs show that its thread varies.
	void Sample()
	{
		const auto now = Clock::now();
		const auto step = std::min(std::chrono::duration<double>(now - g_lastSample).count(), kMaxStep);
		g_lastSample = now;

		const auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell())
			return;
		if (const auto* ui = RE::UI::GetSingleton(); !ui || ui->GameIsPaused())
			return;

		if (g_needCensus.exchange(false)) {
			TakeCensus();
			return;
		}

		g_playedSeconds += step;
		bool recheckFrequencies = AddLateStations();
		const float tuned = ReadTunedFrequency();
		for (auto& station : g_stations)
			if (station.frequency)
				ReadStation(station);

		for (auto& station : g_stations) {
			if (!station.frequency)
				continue;

			const bool isTuned = tuned > 0.0f && SilentRadioFix::SameFrequency(*station.frequency, tuned);
			if (isTuned && !station.state.IsTuned())
				station.reported = Verdict::kAlive;  // so anything wrong is written down again for the listener
			const auto verdict = station.state.Update(station.running, isTuned, station.now, step);

			// Only log changes. Short gaps between tracks are normal and would only fill the log, and
			// the census has just shown the state every station starts in.
			if (verdict != Verdict::kGap && verdict != station.reported) {
				const bool first = !station.reported;
				station.reported = verdict;
				recheckFrequencies = recheckFrequencies || verdict != Verdict::kOff;
				if (isTuned || !first)
					LogVerdict(station, verdict);
			}

			if (station.mayRepair)
				RepairStation(station, verdict, step);
		}
		if (recheckFrequencies)
			LogSharedFrequencies();

		LogTuning(tuned, step);
		LogTunedActivity(tuned);

		if (g_playedSeconds >= g_nextSummary) {
			g_nextSummary += kSummaryEvery;
			LogSummary();
		}
	}

	void StartTimer()
	{
		static std::once_flag once;
		std::call_once(once, []() {
			std::thread([]() {
				for (;;) {
					std::this_thread::sleep_for(kSamplePeriod);
					if (!g_sessionActive || g_taskPending.exchange(true))
						continue;
					F4SE::GetTaskInterface()->AddTask([]() {
						if (g_sessionActive)
							Sample();
						g_taskPending = false;
					});
				}
			}).detach();
		});
	}

	void LoadSettings()
	{
		std::ifstream file(kSettingsPath);
		if (!file)
			REX::WARN("{} not found; using the defaults", kSettingsPath);
		g_settings = SilentRadioFix::ReadSettings(file);
		for (const auto& line : g_settings.problems)
			REX::WARN("setting not understood and ignored: {}", line);

		if (!g_settings.fix) {
			REX::INFO("Mode=log: stations are watched and never changed");
			return;
		}
		const auto join = [](const std::vector<std::string>& a_names) {
			std::string result;
			for (const auto& name : a_names)
				result += (result.empty() ? "" : ", ") + name;
			return result.empty() ? "none"s : result;
		};
		REX::INFO("Mode=fix: the station you are tuned to is restarted when it is stuck, up to {} times", g_settings.maxAttempts);
		REX::INFO("  never touched: {}", join(g_settings.ignore));
		REX::INFO("  also started again after ending: {}", join(g_settings.alwaysOn));
		SilentRadioFix::SceneCommands::Prepare();
	}

	void OnMessage(F4SE::MessagingInterface::Message* a_message)
	{
		switch (a_message->type) {
			case F4SE::MessagingInterface::kPreLoadGame:
				g_sessionActive = false;
				++g_session;
				break;
			case F4SE::MessagingInterface::kPostLoadGame:
			case F4SE::MessagingInterface::kNewGame:
				REX::INFO("==== save loaded or new game started ====");
				++g_session;
				g_needCensus = true;
				g_sessionActive = true;
				StartTimer();
				break;
			default:
				break;
		}
	}
}

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se)
{
	F4SE::Init(a_f4se, F4SE::InitInfo{ .logRotate = 3 });
	LoadSettings();

	const auto* messaging = F4SE::GetMessagingInterface();
	if (!messaging || !F4SE::GetTaskInterface() || !messaging->RegisterListener(OnMessage)) {
		REX::ERROR("could not connect to F4SE; the plugin will do nothing");
		return false;
	}
	return true;
}
