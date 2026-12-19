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

#ifndef PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPAD_H
#define PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPAD_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace Sexy
{

using GamepadId = uint32_t;

inline constexpr size_t kMaxGamepads = 4;

// Physical positions rather than Xbox/PlayStation labels: South is A/Cross,
// East is B/Circle, West is X/Square and North is Y/Triangle.
enum class GamepadButton : uint8_t
{
	South,
	East,
	West,
	North,
	LeftBumper,
	RightBumper,
	Back,
	Start,
	LeftStick,
	RightStick,
	DpadUp,
	DpadDown,
	DpadLeft,
	DpadRight,
	Count,
};

// Stick axes are normalized [-1, 1]: +X is right and +Y is up (cartesian).
// Platform implementations convert their native sign convention.
enum class GamepadAxis : uint8_t
{
	LeftX,
	LeftY,
	RightX,
	RightY,
	Count,
};

// Triggers are normalized [0, 1] and kept separate from digital buttons.
enum class GamepadTrigger : uint8_t
{
	Left,
	Right,
	Count,
};

struct GamepadCapabilities
{
	// Reserved for later iterations. A device reporting false here must never
	// be sent vibration requests, even if its backend can ignore them.
	bool vibration = false;
	bool triggerVibration = false;
	bool motion = false;
	bool touchpad = false;
};

// A snapshot of one connected controller. PollGamepads fills only connected
// devices; disconnected devices are simply absent from the next snapshot.
struct GamepadState
{
	GamepadId id = 0; // stable while this device stays connected
	bool connected = false;
	std::array<bool, static_cast<size_t>(GamepadButton::Count)> buttons{};
	std::array<float, static_cast<size_t>(GamepadAxis::Count)> axes{};
	std::array<float, static_cast<size_t>(GamepadTrigger::Count)> triggers{};
	GamepadCapabilities capabilities{};
};

inline constexpr size_t GamepadButtonIndex(GamepadButton theButton)
{
	return static_cast<size_t>(theButton);
}

inline constexpr size_t GamepadAxisIndex(GamepadAxis theAxis)
{
	return static_cast<size_t>(theAxis);
}

inline constexpr size_t GamepadTriggerIndex(GamepadTrigger theTrigger)
{
	return static_cast<size_t>(theTrigger);
}

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPAD_H
