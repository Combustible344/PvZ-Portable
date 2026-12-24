/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 *
 * PvZ-Portable is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * PvZ-Portable is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with PvZ-Portable. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADACTIONS_H
#define PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADACTIONS_H

#include <array>
#include <cstdint>

#include "platform/Gamepad.h"

namespace Sexy
{

// Gameplay and UI code should use these logical actions rather than physical
// button positions. A binding profile translates the normalized device state
// from a backend into GamepadInputState; remapping a button is therefore a
// GamepadBindings change and needs no edits in screens or the board cursor.
enum class GamepadAction : uint8_t
{
	Confirm,        // A / Cross
	Cancel,         // B / Circle
	ContextWest,    // X / Square: board action, shop shortcut, ...
	ContextNorth,   // Y / Triangle: almanac, next garden, ...
	MenuStart,      // Start / Options
	MenuBack,       // Back / Select / Share
	LeftShoulder,   // LB
	RightShoulder,  // RB
	LeftTrigger,    // LT, digital threshold
	RightTrigger,   // RT, digital threshold
	NavigateUp,     // D-pad
	NavigateDown,
	NavigateLeft,
	NavigateRight,
	LeftStickClick, // L3
	Count,
};

inline constexpr size_t GamepadActionIndex(GamepadAction theAction)
{
	return static_cast<size_t>(theAction);
}

inline constexpr size_t kGamepadActionCount = static_cast<size_t>(GamepadAction::Count);

enum class GamepadActionSource : uint8_t
{
	None,
	Button,
	Trigger,
};

struct GamepadActionBinding
{
	GamepadActionSource source = GamepadActionSource::None;
	uint8_t index = 0;
};

// Edge-triggering, repeat timing and activation still belong to the consumer;
// this profile only answers "is this logical action down?".
class GamepadBindings
{
public:
	static constexpr float kTriggerThreshold = 0.5f;

	GamepadBindings();

	void ResetToDefault();
	void BindButton(GamepadAction theAction, GamepadButton theButton);
	void BindTrigger(GamepadAction theAction, GamepadTrigger theTrigger);
	void Clear(GamepadAction theAction);

	const GamepadActionBinding& GetBinding(GamepadAction theAction) const;
	bool IsDown(GamepadAction theAction, const GamepadState& theState) const;

private:
	std::array<GamepadActionBinding, kGamepadActionCount> mBindings{};
};

// Resolved per-device input snapshot. It contains only logical actions and the
// generic analog axes; raw physical buttons/triggers stay inside the platform
// snapshot and GamepadBindings.
struct GamepadInputState
{
	GamepadId id = 0;
	bool connected = false;
	std::array<bool, kGamepadActionCount> actions{};
	std::array<float, static_cast<size_t>(GamepadAxis::Count)> axes{};
	GamepadCapabilities capabilities{};

	bool IsDown(GamepadAction theAction) const
	{
		return actions[GamepadActionIndex(theAction)];
	}

	float GetAxis(GamepadAxis theAxis) const
	{
		return axes[GamepadAxisIndex(theAxis)];
	}
};

GamepadInputState ResolveGamepadInput(const GamepadState& theState, const GamepadBindings& theBindings);

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADACTIONS_H
