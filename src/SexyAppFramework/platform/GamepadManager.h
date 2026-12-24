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

#ifndef PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADMANAGER_H
#define PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADMANAGER_H

#include <vector>

#include "platform/Gamepad.h"
#include "platform/GamepadActions.h"

namespace Sexy
{

// Platform-independent (but platform-fed) controller snapshot cache.
//
// The platform backend only normalizes physical device state. This class owns
// the per-frame connected-device list, tracks hotplug transitions and resolves
// it through the active GamepadBindings profile into logical GamepadInputState
// snapshots. UI/game code consumes those actions; raw states are kept for
// diagnostics and future per-controller bindings.
class GamepadManager
{
public:
	// Poll the active backend once and replace the connected-device snapshot.
	// Connection changes are logged here, independently of any UI mapping.
	void Update();

	const std::vector<GamepadState>& GetStates() const { return mStates; }
	const std::vector<GamepadInputState>& GetInputs() const { return mInputs; }

	// First connected controller (lowest device id). Version 1 uses this as the
	// single virtual-pointer source; later per-player channels can keep using
	// GetInputs() without changing the platform contract.
	const GamepadState* GetPrimaryState() const;
	const GamepadInputState* GetPrimaryInput() const;

	const GamepadBindings& GetBindings() const { return mBindings; }
	void SetBindings(const GamepadBindings& theBindings);

private:
	void ResolveInputs();

	std::vector<GamepadState> mStates;
	std::vector<GamepadInputState> mInputs;
	GamepadBindings mBindings;
};

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADMANAGER_H
