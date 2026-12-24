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

#include "platform/GamepadManager.h"

#include <algorithm>

#include "misc/Log.h"
#include "platform/Platform.h"

using namespace Sexy;

namespace
{

bool ContainsId(const std::vector<GamepadState>& theStates, GamepadId theId)
{
	return std::any_of(theStates.begin(), theStates.end(),
		[theId](const GamepadState& theState) { return theState.id == theId; });
}

} // namespace

void GamepadManager::Update()
{
	PlatformBackend* aPlatform = GetPlatform();
	std::vector<GamepadState> aNewStates;
	if (aPlatform != nullptr)
	{
		std::array<GamepadState, kMaxGamepads> aPolled{};
		const uint32_t aCapacity = static_cast<uint32_t>(aPolled.size());
		const uint32_t aCount = std::min(aPlatform->PollGamepads(aPolled.data(), aCapacity), aCapacity);
		aNewStates.reserve(aCount);
		for (uint32_t i = 0; i < aCount; ++i)
		{
			if (aPolled[i].connected)
				aNewStates.push_back(aPolled[i]);
		}
	}

	// A stable order makes GetPrimaryState deterministic across backends.
	std::sort(aNewStates.begin(), aNewStates.end(),
		[](const GamepadState& theLeft, const GamepadState& theRight) { return theLeft.id < theRight.id; });

	for (const GamepadState& aState : aNewStates)
	{
		if (!ContainsId(mStates, aState.id))
			LogInfoLn("Gamepad {} connected", aState.id);
	}
	for (const GamepadState& aState : mStates)
	{
		if (!ContainsId(aNewStates, aState.id))
			LogInfoLn("Gamepad {} disconnected", aState.id);
	}
	mStates = std::move(aNewStates);
	ResolveInputs();
}

const GamepadState* GamepadManager::GetPrimaryState() const
{
	return mStates.empty() ? nullptr : &mStates.front();
}

const GamepadInputState* GamepadManager::GetPrimaryInput() const
{
	return mInputs.empty() ? nullptr : &mInputs.front();
}

void GamepadManager::SetBindings(const GamepadBindings& theBindings)
{
	mBindings = theBindings;
	ResolveInputs();
}

void GamepadManager::ResolveInputs()
{
	mInputs.clear();
	mInputs.reserve(mStates.size());
	for (const GamepadState& aState : mStates)
		mInputs.push_back(ResolveGamepadInput(aState, mBindings));
}
