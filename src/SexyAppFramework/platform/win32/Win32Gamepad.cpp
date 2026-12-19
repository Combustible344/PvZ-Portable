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

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <xinput.h>

#include <algorithm>
#include <cmath>

#include "platform/win32/Win32Platform.h"

using namespace Sexy;

namespace
{

float NormalizeStick(SHORT theValue)
{
	return std::clamp(static_cast<float>(theValue) / 32767.0f, -1.0f, 1.0f);
}

bool IsPressed(WORD theButtons, WORD theMask)
{
	return (theButtons & theMask) != 0;
}

} // namespace

// XInput exposes four fixed slots, so slot+1 is stable for the lifetime of a
// connection and cheap to remove from the snapshot when XInputGetState fails.
uint32_t Win32PlatformBackend::PollGamepads(GamepadState* theStates, uint32_t theCapacity)
{
	if (theStates == nullptr || theCapacity == 0)
		return 0;

	const uint32_t aLimit = std::min<uint32_t>(theCapacity, XUSER_MAX_COUNT);
	uint32_t aWritten = 0;
	for (uint32_t i = 0; i < aLimit; ++i)
	{
		XINPUT_STATE aXInput{};
		if (XInputGetState(i, &aXInput) != ERROR_SUCCESS)
			continue;

		const XINPUT_GAMEPAD& aPad = aXInput.Gamepad;
		GamepadState aState;
		aState.id = i + 1;
		aState.connected = true;

		aState.buttons[GamepadButtonIndex(GamepadButton::South)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_A);
		aState.buttons[GamepadButtonIndex(GamepadButton::East)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_B);
		aState.buttons[GamepadButtonIndex(GamepadButton::West)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_X);
		aState.buttons[GamepadButtonIndex(GamepadButton::North)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_Y);
		aState.buttons[GamepadButtonIndex(GamepadButton::LeftBumper)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_LEFT_SHOULDER);
		aState.buttons[GamepadButtonIndex(GamepadButton::RightBumper)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_RIGHT_SHOULDER);
		aState.buttons[GamepadButtonIndex(GamepadButton::Back)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_BACK);
		aState.buttons[GamepadButtonIndex(GamepadButton::Start)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_START);
		aState.buttons[GamepadButtonIndex(GamepadButton::LeftStick)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_LEFT_THUMB);
		aState.buttons[GamepadButtonIndex(GamepadButton::RightStick)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_RIGHT_THUMB);
		aState.buttons[GamepadButtonIndex(GamepadButton::DpadUp)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_DPAD_UP);
		aState.buttons[GamepadButtonIndex(GamepadButton::DpadDown)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_DPAD_DOWN);
		aState.buttons[GamepadButtonIndex(GamepadButton::DpadLeft)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_DPAD_LEFT);
		aState.buttons[GamepadButtonIndex(GamepadButton::DpadRight)] = IsPressed(aPad.wButtons, XINPUT_GAMEPAD_DPAD_RIGHT);

		aState.axes[GamepadAxisIndex(GamepadAxis::LeftX)] = NormalizeStick(aPad.sThumbLX);
		aState.axes[GamepadAxisIndex(GamepadAxis::LeftY)] = NormalizeStick(aPad.sThumbLY);
		aState.axes[GamepadAxisIndex(GamepadAxis::RightX)] = NormalizeStick(aPad.sThumbRX);
		aState.axes[GamepadAxisIndex(GamepadAxis::RightY)] = NormalizeStick(aPad.sThumbRY);

		aState.triggers[GamepadTriggerIndex(GamepadTrigger::Left)] = static_cast<float>(aPad.bLeftTrigger) / 255.0f;
		aState.triggers[GamepadTriggerIndex(GamepadTrigger::Right)] = static_cast<float>(aPad.bRightTrigger) / 255.0f;

		theStates[aWritten++] = std::move(aState);
	}
	return aWritten;
}

#endif // _WIN32
