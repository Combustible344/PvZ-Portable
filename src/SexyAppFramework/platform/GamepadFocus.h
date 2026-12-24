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

#ifndef PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADFOCUS_H
#define PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADFOCUS_H

#include <array>
#include <cstdint>
#include <memory>

#include "misc/Rect.h"
#include "platform/GamepadActions.h"

namespace Sexy
{

class SexyAppBase;
class Graphics;
class Image;
class Widget;

// Gamepad UI navigation. It deliberately never moves the logical mouse
// pointer: it discovers focusable widgets in the live widget tree and moves a
// separate focus selection between them.
class GamepadFocus
{
public:
	explicit GamepadFocus(SexyAppBase* theApp);
	~GamepadFocus();

	void Update(const GamepadInputState* theState);

	// Called when the app is backgrounded or loses window focus. The focus
	// selection is kept, but held inputs must return to neutral before they can
	// act again.
	void Suspend();

	// Draw the four-corner focus frame. Called after WidgetManager::DrawScreen.
	bool DrawOverlay(Graphics& theGraphics);

private:
	void RefreshFocus();
	void Navigate(int theDirection);
	void ActivateFocused();
	void SendBack();
	int ReadNavigationDirection(const GamepadInputState& theState);
	void MarkFocusDirty();

	SexyAppBase* mApp = nullptr;
	Widget* mFocusedWidget = nullptr;
	Rect mFocusRect{0, 0, 0, 0};
	bool mFocusVisible = false;
	bool mHasController = false;
	bool mSuppressUntilNeutral = false;
	bool mConfirmHeld = false;
	bool mBackHeld = false;
	int mActiveDirection = -1;
	int mStickDirection = -1;
	uint32_t mNextRepeatTick = 0;
	std::array<std::unique_ptr<Image>, 4> mFocusCornerImages;
};

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_GAMEPADFOCUS_H
