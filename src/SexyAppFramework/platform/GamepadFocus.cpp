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

#include "platform/GamepadFocus.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "SexyAppBase.h"
#include "graphics/Graphics.h"
#include "graphics/MemoryImage.h"
#include "misc/KeyCodes.h"
#include "platform/GamepadFocusFrame.inl"
#include "platform/Platform.h"
#include "widget/Widget.h"
#include "widget/WidgetManager.h"

using namespace Sexy;

namespace
{

constexpr int kFocusFrameMargin = 3;
constexpr float kStickPressThreshold = 0.55f;
constexpr float kStickReleaseThreshold = 0.35f;
constexpr uint32_t kNavigationRepeatDelayMs = 350;
constexpr uint32_t kNavigationRepeatIntervalMs = 120;

enum FocusDirection
{
	FOCUS_UP = 0,
	FOCUS_RIGHT,
	FOCUS_DOWN,
	FOCUS_LEFT,
};

bool IsInDirection(int theDirection, double theDx, double theDy, double& thePrimary, double& thePerpendicular)
{
	switch (theDirection)
	{
		case FOCUS_UP:
			thePrimary = -theDy;
			thePerpendicular = std::abs(theDx);
			break;
		case FOCUS_RIGHT:
			thePrimary = theDx;
			thePerpendicular = std::abs(theDy);
			break;
		case FOCUS_DOWN:
			thePrimary = theDy;
			thePerpendicular = std::abs(theDx);
			break;
		case FOCUS_LEFT:
			thePrimary = -theDx;
			thePerpendicular = std::abs(theDy);
			break;
		default:
			return false;
	}
	return thePrimary > 0.0;
}

bool SameRect(const Rect& theLeft, const Rect& theRight)
{
	return theLeft.mX == theRight.mX && theLeft.mY == theRight.mY
		&& theLeft.mWidth == theRight.mWidth && theLeft.mHeight == theRight.mHeight;
}

Rect WidgetRect(Widget* theWidget)
{
	const Point aPosition = theWidget->GetAbsPos();
	return Rect(aPosition.mX, aPosition.mY, theWidget->mWidth, theWidget->mHeight);
}

bool IsAboveModal(WidgetManager* theManager, Widget* theWidget)
{
	Widget* aBaseModal = theManager->mBaseModalWidget;
	if (aBaseModal == nullptr || theWidget == aBaseModal)
		return true;
	return !theManager->IsBelow(theWidget, aBaseModal);
}

void CollectFocusables(WidgetManager* theManager, WidgetContainer* theContainer, std::vector<Widget*>& theFocusables)
{
	for (Widget* aWidget : theContainer->mWidgets)
	{
		if (aWidget == nullptr || !aWidget->mVisible)
			continue;

		if (!aWidget->mDisabled && aWidget->mWidth > 0 && aWidget->mHeight > 0
			&& aWidget->IsFocusable() && IsAboveModal(theManager, aWidget))
		{
			const Rect aRect = WidgetRect(aWidget);
			const Rect& aScreen = theManager->mMouseDestRect;
			if (aRect.mX < aScreen.mX + aScreen.mWidth && aRect.mX + aRect.mWidth > aScreen.mX
				&& aRect.mY < aScreen.mY + aScreen.mHeight && aRect.mY + aRect.mHeight > aScreen.mY)
			{
				theFocusables.push_back(aWidget);
			}
		}

		CollectFocusables(theManager, aWidget, theFocusables);
	}
}

bool ContainsWidget(const std::vector<Widget*>& theWidgets, const Widget* theWidget)
{
	return theWidget != nullptr && std::find(theWidgets.begin(), theWidgets.end(), theWidget) != theWidgets.end();
}

Widget* ChooseInitialFocus(WidgetManager* theManager, const std::vector<Widget*>& theCandidates)
{
	if (theCandidates.empty())
		return nullptr;

	// If the mouse or keyboard already points at a focusable control, start
	// there instead of choosing another control in the same screen.
	if (ContainsWidget(theCandidates, theManager->mOverWidget))
		return theManager->mOverWidget;
	if (ContainsWidget(theCandidates, theManager->mFocusWidget))
		return theManager->mFocusWidget;

	const Rect& aScreen = theManager->mMouseDestRect;
	const double anAnchorX = aScreen.mX + aScreen.mWidth / 2.0;
	const double anAnchorY = aScreen.mY + aScreen.mHeight * 0.25;
	Widget* aBest = nullptr;
	double aBestScore = 0.0;
	for (Widget* aWidget : theCandidates)
	{
		const Rect aRect = WidgetRect(aWidget);
		const double aCenterX = aRect.mX + aRect.mWidth / 2.0;
		const double aCenterY = aRect.mY + aRect.mHeight / 2.0;
		const double aScore = std::abs(aCenterX - anAnchorX) + std::abs(aCenterY - anAnchorY) * 0.65;
		if (aBest == nullptr || aScore < aBestScore)
		{
			aBest = aWidget;
			aBestScore = aScore;
		}
	}
	return aBest;
}

} // namespace

GamepadFocus::GamepadFocus(SexyAppBase* theApp)
	: mApp(theApp)
{
}

GamepadFocus::~GamepadFocus() = default;

void GamepadFocus::MarkFocusDirty()
{
	if (mApp != nullptr && mApp->mWidgetManager != nullptr)
	{
		mApp->mWidgetManager->MarkAllDirty();
		mApp->mHasPendingDraw = true;
	}
}

int GamepadFocus::ReadNavigationDirection(const GamepadState& theState)
{
	const bool aDpadUp = theState.buttons[GamepadButtonIndex(GamepadButton::DpadUp)];
	const bool aDpadDown = theState.buttons[GamepadButtonIndex(GamepadButton::DpadDown)];
	const bool aDpadLeft = theState.buttons[GamepadButtonIndex(GamepadButton::DpadLeft)];
	const bool aDpadRight = theState.buttons[GamepadButtonIndex(GamepadButton::DpadRight)];
	if (aDpadUp || aDpadDown || aDpadLeft || aDpadRight)
	{
		mStickDirection = -1;
		if (aDpadUp)
			return FOCUS_UP;
		if (aDpadRight)
			return FOCUS_RIGHT;
		if (aDpadDown)
			return FOCUS_DOWN;
		return FOCUS_LEFT;
	}

	const float aX = theState.axes[GamepadAxisIndex(GamepadAxis::LeftX)];
	const float aY = theState.axes[GamepadAxisIndex(GamepadAxis::LeftY)];
	const float aMagnitude = std::max(std::abs(aX), std::abs(aY));
	if (mStickDirection < 0)
	{
		if (aMagnitude < kStickPressThreshold)
			return -1;
	}
	else
	{
		if (aMagnitude <= kStickReleaseThreshold)
		{
			mStickDirection = -1;
			return -1;
		}
		if (aMagnitude < kStickPressThreshold)
			return mStickDirection;
	}

	if (std::abs(aX) >= std::abs(aY))
		mStickDirection = aX > 0.0f ? FOCUS_RIGHT : FOCUS_LEFT;
	else
		mStickDirection = aY > 0.0f ? FOCUS_UP : FOCUS_DOWN;
	return mStickDirection;
}

void GamepadFocus::RefreshFocus()
{
	if (mApp == nullptr || mApp->mWidgetManager == nullptr)
		return;

	std::vector<Widget*> aCandidates;
	if (mHasController)
		CollectFocusables(mApp->mWidgetManager.get(), mApp->mWidgetManager.get(), aCandidates);

	Widget* anOldFocus = mFocusedWidget;
	Widget* aNewFocus = ContainsWidget(aCandidates, mFocusedWidget)
		? mFocusedWidget
		: ChooseInitialFocus(mApp->mWidgetManager.get(), aCandidates);

	Rect aNewRect{0, 0, 0, 0};
	if (aNewFocus != nullptr)
		aNewRect = WidgetRect(aNewFocus);

	bool aChanged = aNewFocus != anOldFocus || mFocusVisible != (mHasController && aNewFocus != nullptr);
	if (!SameRect(mFocusRect, aNewRect))
		aChanged = true;

	mFocusedWidget = aNewFocus;
	mFocusRect = aNewRect;
	mFocusVisible = mHasController && aNewFocus != nullptr;

	if (aChanged)
		MarkFocusDirty();
}

void GamepadFocus::Navigate(int theDirection)
{
	if (mFocusedWidget == nullptr)
		return;

	if (theDirection == FOCUS_LEFT || theDirection == FOCUS_RIGHT)
	{
		const int aDelta = theDirection == FOCUS_RIGHT ? 1 : -1;
		if (mFocusedWidget->AdjustFocus(aDelta))
		{
			RefreshFocus();
			return;
		}
	}

	std::vector<Widget*> aCandidates;
	CollectFocusables(mApp->mWidgetManager.get(), mApp->mWidgetManager.get(), aCandidates);
	if (!ContainsWidget(aCandidates, mFocusedWidget))
		return;

	const Rect aCurrentRect = WidgetRect(mFocusedWidget);
	const double aCurrentX = aCurrentRect.mX + aCurrentRect.mWidth / 2.0;
	const double aCurrentY = aCurrentRect.mY + aCurrentRect.mHeight / 2.0;

	Widget* aBest = nullptr;
	double aBestScore = 0.0;
	for (Widget* aCandidate : aCandidates)
	{
		if (aCandidate == mFocusedWidget)
			continue;

		const Rect aCandidateRect = WidgetRect(aCandidate);
		const double aDx = aCandidateRect.mX + aCandidateRect.mWidth / 2.0 - aCurrentX;
		const double aDy = aCandidateRect.mY + aCandidateRect.mHeight / 2.0 - aCurrentY;
		double aPrimary = 0.0;
		double aPerpendicular = 0.0;
		if (!IsInDirection(theDirection, aDx, aDy, aPrimary, aPerpendicular))
			continue;

		// Prefer candidates that line up with the current control, while still
		// allowing a reasonably diagonal neighbor when the menu is irregular.
		if (aPerpendicular > aPrimary * 1.1 + 48.0)
			continue;

		const bool anOverlap = (theDirection == FOCUS_UP || theDirection == FOCUS_DOWN)
			? (aCandidateRect.mX < aCurrentRect.mX + aCurrentRect.mWidth
				&& aCandidateRect.mX + aCandidateRect.mWidth > aCurrentRect.mX)
			: (aCandidateRect.mY < aCurrentRect.mY + aCurrentRect.mHeight
				&& aCandidateRect.mY + aCandidateRect.mHeight > aCurrentRect.mY);
		const double aScore = aPrimary + aPerpendicular * (anOverlap ? 0.5 : 2.0);
		if (aBest == nullptr || aScore < aBestScore)
		{
			aBest = aCandidate;
			aBestScore = aScore;
		}
	}

	if (aBest != nullptr)
	{
		mFocusedWidget = aBest;
		RefreshFocus();
	}
}

void GamepadFocus::ActivateFocused()
{
	if (mFocusedWidget == nullptr)
		return;

	mFocusedWidget->ActivateFocus();
	// Activation may close a dialog or change screens and delete the focused
	// widget. RefreshFocus only compares raw addresses before dereferencing.
	RefreshFocus();
}

void GamepadFocus::SendBack()
{
	if (mApp == nullptr || mApp->mWidgetManager == nullptr)
		return;

	mApp->mWidgetManager->KeyDown(KEYCODE_ESCAPE);
	mApp->mWidgetManager->KeyUp(KEYCODE_ESCAPE);
	RefreshFocus();
}

void GamepadFocus::Update(const GamepadState* theState)
{
	if (mApp == nullptr || mApp->mWidgetManager == nullptr)
		return;

	if (mApp->IsSceneGamepadFocusOverridden())
	{
		// A scene-specific controller owns the gamepad. Hide the generic UI
		// focus frame and require neutral input before menu focus can act
		// again after the player returns to a dialog/menu.
		if (mFocusVisible || mFocusedWidget != nullptr || mFocusRect.mWidth != 0 || mFocusRect.mHeight != 0)
		{
			mFocusedWidget = nullptr;
			mFocusVisible = false;
			mFocusRect = Rect(0, 0, 0, 0);
			MarkFocusDirty();
		}
		mHasController = theState != nullptr;
		mSuppressUntilNeutral = true;
		mConfirmHeld = false;
		mBackHeld = false;
		mActiveDirection = -1;
		mStickDirection = -1;
		return;
	}

	if (theState == nullptr)
	{
		if (mHasController)
		{
			mHasController = false;
			mFocusedWidget = nullptr;
			mFocusVisible = false;
			mFocusRect = Rect(0, 0, 0, 0);
			MarkFocusDirty();
		}
		mConfirmHeld = false;
		mBackHeld = false;
		mActiveDirection = -1;
		mStickDirection = -1;
		mSuppressUntilNeutral = false;
		return;
	}

	if (!mHasController)
	{
		mHasController = true;
		mSuppressUntilNeutral = true;
		mConfirmHeld = false;
		mBackHeld = false;
		mActiveDirection = -1;
		mStickDirection = -1;
	}

	RefreshFocus();

	const float aX = theState->axes[GamepadAxisIndex(GamepadAxis::LeftX)];
	const float aY = theState->axes[GamepadAxisIndex(GamepadAxis::LeftY)];
	const bool aNeutral = !theState->buttons[GamepadButtonIndex(GamepadButton::South)]
		&& !theState->buttons[GamepadButtonIndex(GamepadButton::East)]
		&& !theState->buttons[GamepadButtonIndex(GamepadButton::DpadUp)]
		&& !theState->buttons[GamepadButtonIndex(GamepadButton::DpadDown)]
		&& !theState->buttons[GamepadButtonIndex(GamepadButton::DpadLeft)]
		&& !theState->buttons[GamepadButtonIndex(GamepadButton::DpadRight)]
		&& std::abs(aX) <= kStickReleaseThreshold && std::abs(aY) <= kStickReleaseThreshold;

	if (mSuppressUntilNeutral)
	{
		if (aNeutral)
		{
			mSuppressUntilNeutral = false;
			mActiveDirection = -1;
			mStickDirection = -1;
		}
		else
		{
			mConfirmHeld = theState->buttons[GamepadButtonIndex(GamepadButton::South)];
			mBackHeld = theState->buttons[GamepadButtonIndex(GamepadButton::East)];
			mActiveDirection = -1;
			mStickDirection = -1;
			return;
		}
	}

	const int aDirection = ReadNavigationDirection(*theState);
	const uint32_t aNow = PlatformGetTicks();
	if (aDirection >= 0)
	{
		if (aDirection != mActiveDirection)
		{
			mActiveDirection = aDirection;
			Navigate(aDirection);
			mNextRepeatTick = aNow + kNavigationRepeatDelayMs;
			return;
		}
		if (static_cast<int32_t>(aNow - mNextRepeatTick) >= 0)
		{
			Navigate(aDirection);
			mNextRepeatTick = aNow + kNavigationRepeatIntervalMs;
			return;
		}
	}
	else
	{
		mActiveDirection = -1;
	}

	const bool aConfirm = theState->buttons[GamepadButtonIndex(GamepadButton::South)];
	if (aConfirm)
	{
		if (!mConfirmHeld)
		{
			mConfirmHeld = true;
			ActivateFocused();
			return;
		}
	}
	else
	{
		mConfirmHeld = false;
	}

	const bool aBack = theState->buttons[GamepadButtonIndex(GamepadButton::East)];
	if (aBack)
	{
		if (!mBackHeld)
		{
			mBackHeld = true;
			SendBack();
			return;
		}
	}
	else
	{
		mBackHeld = false;
	}
}

void GamepadFocus::Suspend()
{
	mConfirmHeld = false;
	mBackHeld = false;
	mActiveDirection = -1;
	mStickDirection = -1;
	mSuppressUntilNeutral = true;
}

bool GamepadFocus::DrawOverlay(Graphics& theGraphics)
{
	if (!mFocusVisible || mFocusedWidget == nullptr || mFocusRect.mWidth <= 0 || mFocusRect.mHeight <= 0)
		return false;

	if (mFocusCornerImages[0] == nullptr)
	{
		for (size_t i = 0; i < mFocusCornerImages.size(); ++i)
		{
			std::array<uint32_t, static_cast<size_t>(kGamepadFocusCornerWidth) * kGamepadFocusCornerHeight> aPixels{};
			std::copy_n(kGamepadFocusCornerPixels[i], aPixels.size(), aPixels.begin());
			auto aImage = std::make_unique<MemoryImage>(mApp);
			aImage->SetImageMode(true, true);
			aImage->SetBits(aPixels.data(), kGamepadFocusCornerWidth, kGamepadFocusCornerHeight, true);
			mFocusCornerImages[i] = std::move(aImage);
		}
	}

	const int aLeft = mFocusRect.mX - kFocusFrameMargin;
	const int aTop = mFocusRect.mY - kFocusFrameMargin;
	const int aRight = mFocusRect.mX + mFocusRect.mWidth + kFocusFrameMargin;
	const int aBottom = mFocusRect.mY + mFocusRect.mHeight + kFocusFrameMargin;
	theGraphics.DrawImage(mFocusCornerImages[0].get(), aLeft, aTop);
	theGraphics.DrawImage(mFocusCornerImages[1].get(), aRight - kGamepadFocusCornerWidth, aTop);
	theGraphics.DrawImage(mFocusCornerImages[2].get(), aLeft, aBottom - kGamepadFocusCornerHeight);
	theGraphics.DrawImage(mFocusCornerImages[3].get(), aRight - kGamepadFocusCornerWidth, aBottom - kGamepadFocusCornerHeight);
	return true;
}
