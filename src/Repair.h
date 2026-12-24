#pragma once

#include <cstdint>
#include <functional>

// The only code that changes the game. It sends the same two console commands that
// brought Classical and Atomic Radio back when typed by hand.
namespace SilentRadioFix::SceneCommands
{
	// Looks up the console function now, so a missing address shows at startup and not in play.
	void Prepare();

	// a_stillValid is asked right before the command runs; a load in between cancels it.
	void Stop(std::uint32_t a_sceneID, std::function<bool()> a_stillValid);
	void Start(std::uint32_t a_sceneID, std::function<bool()> a_stillValid);
}
