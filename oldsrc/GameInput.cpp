#include "GameInput.h"
#include "Console.h"

#include <algorithm>
#include <string>
#include <vector>

namespace
{
	constexpr int kMaxSlot = 5;

	struct HeldButton
	{
		const char* name;
		u32 bit;
		const char* description;
		int down;
	};

	HeldButton g_buttons[] =
	{
		{ "attack", INPUT_ATTACK, "firing the weapon", 0 },
		{ "attack2", INPUT_ATTACK2, "the weapon's secondary fire", 0 },
		{ "reload", INPUT_RELOAD, "reloading", 0 },
		{ "use", INPUT_USE, "using the person or thing in front of you", 0 },
	};

	i32 g_pendingSelect = 0;
}

void GameInput_RegisterCommands(Console& console)
{
	for (HeldButton& button : g_buttons)
	{
		HeldButton* held = &button;
		console.RegisterCommand(std::string("+") + button.name, [held](const std::vector<std::string>&)
			{
				held->down = (std::min)(held->down + 1, 2);
			}, button.description);
		console.RegisterCommand(std::string("-") + button.name, [held](const std::vector<std::string>&)
			{
				held->down = (std::max)(held->down - 1, 0);
			}, std::string("Stop ") + button.description);
	}
	for (int slot = 1; slot <= kMaxSlot; ++slot)
	{
		console.RegisterCommand("slot" + std::to_string(slot), [slot](const std::vector<std::string>&)
			{
				g_pendingSelect = slot;
			}, "Switch to the weapon in slot " + std::to_string(slot));
	}
	console.RegisterCommand("lastinv", [](const std::vector<std::string>&)
		{
			g_pendingSelect = -1;
		}, "Switch back to the weapon held before this one");
}

u32 GameInput_GetButtons()
{
	u32 buttons = 0;
	for (const HeldButton& button : g_buttons)
	{
		if (button.down > 0)
			buttons |= button.bit;
	}
	return buttons;
}

i32 GameInput_TakeWeaponSelect()
{
	const i32 request = g_pendingSelect;
	g_pendingSelect = 0;
	return request;
}
