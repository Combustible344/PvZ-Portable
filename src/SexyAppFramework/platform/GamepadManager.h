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

namespace Sexy
{

// Platform-independent (but platform-fed) controller snapshot cache.
//
// The platform backend only normalizes device state. This class owns the
// per-frame connected-device list and tracks hotplug transitions. It does not
// assign devices to players or turn buttons into game actions; callers can
// build those layers on top of GetStates().
class GamepadManager
{
public:
	// Poll the active backend once and replace the connected-device snapshot.
	// Connection changes are logged here, independently of any UI mapping.
	void Update();

	const std::vector<GamepadState>& GetStates() const { return mStates; }

	// First connected controller (lowest device id). Version 1 uses this as the
	// single virtual-pointer source; later per-player channels can keep using
	// GetStates() without changing the platform contract.
	const GamepadState* GetPrimaryState() const;

private:
	std::vector<GamepadState> mStates;
};

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADMANAGER_H
