#include "Repair.h"

namespace
{
	// The UI queue runs where the game handles menus, the console included.
	void Send(std::string_view a_command, std::uint32_t a_sceneID, std::function<bool()> a_stillValid)
	{
		F4SE::GetTaskInterface()->AddUITask([a_sceneID, command = std::format("{} {:08X}", a_command, a_sceneID), stillValid = std::move(a_stillValid)]() {
			if (!stillValid()) {
				REX::INFO("COMMAND  {} dropped, because another save is loading", command);
				return;
			}
			if (!RE::TESForm::GetFormByID<RE::BGSScene>(a_sceneID)) {
				REX::INFO("COMMAND  {} dropped, because the scene no longer exists", command);
				return;
			}
			REX::INFO("COMMAND  {}", command);
			RE::Console::ExecuteCommand(command.c_str());
			REX::INFO("COMMAND  {} returned", command);
		});
	}
}

namespace SilentRadioFix::SceneCommands
{
	void Prepare()
	{
		REX::INFO("looking up the console function");
		REX::INFO("console function found at offset {:X}", RE::ID::Console::ExecuteCommand.offset());
	}

	void Stop(std::uint32_t a_sceneID, std::function<bool()> a_stillValid)
	{
		Send("StopScene", a_sceneID, std::move(a_stillValid));
	}

	void Start(std::uint32_t a_sceneID, std::function<bool()> a_stillValid)
	{
		Send("StartScene", a_sceneID, std::move(a_stillValid));
	}
}
