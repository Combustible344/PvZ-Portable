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

#include "platform/GamepadActions.h"

namespace Sexy
{

GamepadBindings::GamepadBindings()
{
	ResetToDefault();
}

void GamepadBindings::ResetToDefault()
{
	mBindings.fill({});

	BindButton(GamepadAction::Confirm, GamepadButton::South);
	BindButton(GamepadAction::Cancel, GamepadButton::East);
	BindButton(GamepadAction::ContextWest, GamepadButton::West);
	BindButton(GamepadAction::ContextNorth, GamepadButton::North);
	BindButton(GamepadAction::MenuStart, GamepadButton::Start);
	BindButton(GamepadAction::MenuBack, GamepadButton::Back);
	BindButton(GamepadAction::LeftShoulder, GamepadButton::LeftBumper);
	BindButton(GamepadAction::RightShoulder, GamepadButton::RightBumper);
	BindTrigger(GamepadAction::LeftTrigger, GamepadTrigger::Left);
	BindTrigger(GamepadAction::RightTrigger, GamepadTrigger::Right);
	BindButton(GamepadAction::NavigateUp, GamepadButton::DpadUp);
	BindButton(GamepadAction::NavigateDown, GamepadButton::DpadDown);
	BindButton(GamepadAction::NavigateLeft, GamepadButton::DpadLeft);
	BindButton(GamepadAction::NavigateRight, GamepadButton::DpadRight);
	BindButton(GamepadAction::LeftStickClick, GamepadButton::LeftStick);
}

void GamepadBindings::BindButton(GamepadAction theAction, GamepadButton theButton)
{
	if (theAction >= GamepadAction::Count || theButton >= GamepadButton::Count)
		return;
	GamepadActionBinding& aBinding = mBindings[GamepadActionIndex(theAction)];
	aBinding.source = GamepadActionSource::Button;
	aBinding.index = static_cast<uint8_t>(theButton);
}

void GamepadBindings::BindTrigger(GamepadAction theAction, GamepadTrigger theTrigger)
{
	if (theAction >= GamepadAction::Count || theTrigger >= GamepadTrigger::Count)
		return;
	GamepadActionBinding& aBinding = mBindings[GamepadActionIndex(theAction)];
	aBinding.source = GamepadActionSource::Trigger;
	aBinding.index = static_cast<uint8_t>(theTrigger);
}

void GamepadBindings::Clear(GamepadAction theAction)
{
	if (theAction >= GamepadAction::Count)
		return;
	mBindings[GamepadActionIndex(theAction)] = {};
}

const GamepadActionBinding& GamepadBindings::GetBinding(GamepadAction theAction) const
{
	return mBindings[GamepadActionIndex(theAction)];
}

bool GamepadBindings::IsDown(GamepadAction theAction, const GamepadState& theState) const
{
	const GamepadActionBinding& aBinding = mBindings[GamepadActionIndex(theAction)];
	switch (aBinding.source)
	{
		case GamepadActionSource::Button:
			return aBinding.index < static_cast<uint8_t>(GamepadButton::Count)
				&& theState.buttons[aBinding.index];
		case GamepadActionSource::Trigger:
			return aBinding.index < static_cast<uint8_t>(GamepadTrigger::Count)
				&& theState.triggers[aBinding.index] > kTriggerThreshold;
		default:
			return false;
	}
}

GamepadInputState ResolveGamepadInput(const GamepadState& theState, const GamepadBindings& theBindings)
{
	GamepadInputState aInput;
	aInput.id = theState.id;
	aInput.connected = theState.connected;
	aInput.axes = theState.axes;
	aInput.capabilities = theState.capabilities;
	for (size_t i = 0; i < kGamepadActionCount; ++i)
		aInput.actions[i] = theBindings.IsDown(static_cast<GamepadAction>(i), theState);
	return aInput;
}

} // namespace Sexy
