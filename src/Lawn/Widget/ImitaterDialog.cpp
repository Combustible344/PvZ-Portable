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
#include <algorithm>
#include <cmath>
#include <memory>

#include "../Plant.h"
#include "GameButton.h"
#include "../SeedPacket.h"
#include "../../LawnApp.h"
#include "../../Resources.h"
#include "ImitaterDialog.h"
#include "SeedChooserScreen.h"
#include "../ToolTipWidget.h"
#include "../../GameConstants.h"
#include "widget/WidgetManager.h"
#include "graphics/Graphics.h"
#include "platform/GamepadManager.h"
#include "platform/Platform.h"

constexpr const int IMITATER_DIALOG_WIDTH = 500;
constexpr const int IMITATER_DIALOG_HEIGHT = 600;

ImitaterDialog::ImitaterDialog() :
	LawnDialog(gLawnApp, Dialogs::DIALOG_IMITATER, true, "[CHOOSE_SEED_TO_COPY]", "", "[DIALOG_BUTTON_OK]", Dialog::BUTTONS_YES_NO)
{
	CalcSize(IMITATER_DIALOG_WIDTH - mWidth, IMITATER_DIALOG_HEIGHT - mHeight);
	mToolTip = std::make_unique<ToolTipWidget>();
	mClip = false;
	mToolTipSeed = SeedType::SEED_NONE;
	mLawnYesButton->mBtnNoDraw = true;
	mLawnYesButton->mMouseVisible = false;
	mLawnNoButton->mBtnNoDraw = true;
	mLawnNoButton->mMouseVisible = false;
}

ImitaterDialog::~ImitaterDialog() = default;

SeedType ImitaterDialog::SeedHitTest(int x, int y)
{
	for (SeedType aSeedType = (SeedType)0; aSeedType < SeedType::SEED_GATLINGPEA; aSeedType = (SeedType)(aSeedType + 1))
	{
		if (mApp->HasSeedType(aSeedType))
		{
			int aSeedX, aSeedY;
			GetSeedPosition(aSeedType, aSeedX, aSeedY);
			if (Rect(aSeedX, aSeedY, SEED_PACKET_WIDTH, SEED_PACKET_HEIGHT).Contains(x, y))
			{
				return aSeedType;
			}
		}
	}
	return SeedType::SEED_NONE;
}

void ImitaterDialog::UpdateCursor()
{
	SeedType aSeedType = SeedHitTest(mApp->mWidgetManager->mLastMouseX - mX, mApp->mWidgetManager->mLastMouseY - mY);
	if (aSeedType != SeedType::SEED_NONE && !mApp->mSeedChooserScreen->SeedNotAllowedToPick(aSeedType))
	{
		mApp->SetCursor(CURSOR_HAND);
	}
	else
	{
		mApp->SetCursor(CURSOR_POINTER);
	}
}

void ImitaterDialog::Update()
{
	LawnDialog::Update();
	ShowToolTip();
	UpdateCursor();

	const Sexy::GamepadState* aGamepadState = nullptr;
	if (mApp->GetDialogCount() == 1 && mApp->mGamepadManager != nullptr)
		aGamepadState = mApp->mGamepadManager->GetPrimaryState();
	UpdateGamepad(aGamepadState);
}

void ImitaterDialog::GetSeedPosition(int theIndex, int& x, int& y)
{
	x = (theIndex % 8) * (SEED_PACKET_WIDTH + 1) + mWidth / 2 - 210;
	y = (theIndex / 8) * (SEED_PACKET_HEIGHT + 1) + 112;
}

void ImitaterDialog::Draw(Graphics* g)
{
	LawnDialog::Draw(g);
	g->SetLinearBlend(true);
	for (SeedType aSeedType = (SeedType)0; aSeedType < SeedType::SEED_GATLINGPEA; aSeedType = (SeedType)(aSeedType + 1))
	{
		if (mApp->HasSeedType(aSeedType))
		{
			int aSeedX, aSeedY;
			GetSeedPosition(aSeedType, aSeedX, aSeedY);
			bool aGrayed = mApp->mSeedChooserScreen->SeedNotAllowedToPick(aSeedType) || mApp->mSeedChooserScreen->SeedNotRecommendedToPick(aSeedType);
			DrawSeedPacket(g, aSeedX, aSeedY, SeedType::SEED_IMITATER, aSeedType, 0, aGrayed ? 115 : 255, true, false);
		}
	}
	if (mGamepadActive)
	{
		int aSeedX, aSeedY;
		GetSeedPosition(mGamepadSeedIndex, aSeedX, aSeedY);
		const Color aPreviousColor = g->GetColor();
		g->SetColor(Color(255, 255, 0, 255));
		g->DrawRect(aSeedX - 3, aSeedY - 3, SEED_PACKET_WIDTH + 6, SEED_PACKET_HEIGHT + 6);
		g->DrawRect(aSeedX - 4, aSeedY - 4, SEED_PACKET_WIDTH + 8, SEED_PACKET_HEIGHT + 8);
		g->SetColor(aPreviousColor);
	}
	mToolTip->Draw(g);
}

void ImitaterDialog::ShowToolTip()
{
	if (!mApp->mWidgetManager->mMouseIn || !mApp->mActive)
	{
		RemoveToolTip();
		return;
	}

	SeedType aSeedType = SeedHitTest(mApp->mWidgetManager->mLastMouseX - mX, mApp->mWidgetManager->mLastMouseY - mY);
	if (aSeedType == SeedType::SEED_NONE)
	{
		RemoveToolTip();
	}
	else if (aSeedType != mToolTipSeed)
	{
		RemoveToolTip();
		uint32_t aRecFlags = mApp->mSeedChooserScreen->SeedNotRecommendedToPick(aSeedType);
		if (mApp->mSeedChooserScreen->SeedNotAllowedToPick(aSeedType))
		{
			mToolTip->SetWarningText("[NOT_ALLOWED_ON_THIS_LEVEL]");
		}
		else if (aRecFlags)
		{
			if (TestBit(aRecFlags, NotRecommend::NOT_RECOMMENDED_NOCTURNAL))
			{
				mToolTip->SetWarningText("[NOCTURNAL_WARNING]");
			}
			else
			{
				mToolTip->SetWarningText("[NOT_RECOMMENDED_FOR_LEVEL]");
			}
		}
		else
		{
			mToolTip->SetWarningText("");
		}
		mToolTip->SetTitle(Plant::GetNameString(SeedType::SEED_IMITATER, aSeedType));
		mToolTip->SetLabel(Plant::GetToolTip(aSeedType));

		int aSeedX, aSeedY;
		GetSeedPosition(aSeedType, aSeedX, aSeedY);
		mToolTip->mX = (SEED_PACKET_WIDTH - mToolTip->mWidth) / 2 + aSeedX;
		mToolTip->mY = SEED_PACKET_HEIGHT + aSeedY;
		mToolTip->mVisible = true;
		mToolTipSeed = aSeedType;
	}
}

void ImitaterDialog::RemoveToolTip()
{
	mToolTip->mVisible = false;
	mToolTipSeed = SeedType::SEED_NONE;
}

void ImitaterDialog::MouseDown(int x, int y, int theClickCount)
{
	SeedType aSeedType = SeedHitTest(x, y);
	if (aSeedType != SeedType::SEED_NONE)
	{
		SeedChooserScreen* aSeedChooser = mApp->mSeedChooserScreen.get();
		if (!aSeedChooser->SeedNotAllowedToPick(aSeedType))
		{
			ChosenSeed& aImitater = aSeedChooser->mChosenSeeds[SeedType::SEED_IMITATER];
			aImitater.mSeedState = ChosenSeedState::SEED_IN_CHOOSER;
			aImitater.mImitaterType = aSeedType;
			aImitater.mX = aSeedChooser->mImitaterButton->mX;
			aImitater.mY = aSeedChooser->mImitaterButton->mY;
			aSeedChooser->ClickedSeedInChooser(aImitater);
			aSeedChooser->UpdateImitaterButton();
			mApp->KillDialog(mId);
		}
	}
	else
	{
		Widget::MouseDown(x, y, theClickCount);
	}
}

void ImitaterDialog::MoveGamepadSeed(int theColumnDelta, int theRowDelta)
{
	const int aColumn = std::clamp(mGamepadSeedIndex % 8 + theColumnDelta, 0, 7);
	const int aRow = std::clamp(mGamepadSeedIndex / 8 + theRowDelta, 0, 4);
	mGamepadSeedIndex = aRow * 8 + aColumn;
}

void ImitaterDialog::ActivateGamepadSeed()
{
	if (mGamepadSeedIndex < 0 || mGamepadSeedIndex >= SeedType::SEED_GATLINGPEA)
		return;

	const SeedType aSeedType = static_cast<SeedType>(mGamepadSeedIndex);
	if (!mApp->HasSeedType(aSeedType) || mApp->mSeedChooserScreen == nullptr
		|| mApp->mSeedChooserScreen->SeedNotAllowedToPick(aSeedType))
	{
		mApp->PlaySample(Sexy::SOUND_BUZZER);
		return;
	}

	int aSeedX, aSeedY;
	GetSeedPosition(mGamepadSeedIndex, aSeedX, aSeedY);
	MouseDown(aSeedX + SEED_PACKET_WIDTH / 2, aSeedY + SEED_PACKET_HEIGHT / 2, 1);
}

void ImitaterDialog::UpdateGamepad(const Sexy::GamepadState* theState)
{
	if (theState == nullptr)
	{
		mGamepadActive = false;
		mGamepadSuppressUntilNeutral = false;
		mGamepadConfirmHeld = false;
		mGamepadBackHeld = false;
		mGamepadDirection = -1;
		mGamepadStickDirection = -1;
		return;
	}

	if (!mGamepadActive)
	{
		mGamepadActive = true;
		mGamepadSuppressUntilNeutral = true;
		mGamepadConfirmHeld = false;
		mGamepadBackHeld = false;
		mGamepadDirection = -1;
		mGamepadStickDirection = -1;
		mGamepadSeedIndex = 0;
	}

	if (mGamepadSeedIndex < 0 || mGamepadSeedIndex >= SeedType::SEED_GATLINGPEA)
		mGamepadSeedIndex = 0;

	const bool aSouth = theState->buttons[GamepadButtonIndex(GamepadButton::South)];
	const bool aEast = theState->buttons[GamepadButtonIndex(GamepadButton::East)];
	const bool aBack = theState->buttons[GamepadButtonIndex(GamepadButton::Back)];
	const bool aDpadUp = theState->buttons[GamepadButtonIndex(GamepadButton::DpadUp)];
	const bool aDpadDown = theState->buttons[GamepadButtonIndex(GamepadButton::DpadDown)];
	const bool aDpadLeft = theState->buttons[GamepadButtonIndex(GamepadButton::DpadLeft)];
	const bool aDpadRight = theState->buttons[GamepadButtonIndex(GamepadButton::DpadRight)];
	const float aX = theState->axes[GamepadAxisIndex(GamepadAxis::LeftX)];
	const float aY = theState->axes[GamepadAxisIndex(GamepadAxis::LeftY)];
	const bool aNeutral = !aSouth && !aEast && !aBack
		&& !aDpadUp && !aDpadDown && !aDpadLeft && !aDpadRight
		&& std::abs(aX) <= 0.35f && std::abs(aY) <= 0.35f;
	if (mGamepadSuppressUntilNeutral)
	{
		if (!aNeutral)
			return;
		mGamepadSuppressUntilNeutral = false;
		mGamepadDirection = -1;
		mGamepadStickDirection = -1;
	}

	int aDirection = -1;
	if (aDpadUp || aDpadDown || aDpadLeft || aDpadRight)
	{
		mGamepadStickDirection = -1;
		if (aDpadUp)
			aDirection = 0;
		else if (aDpadRight)
			aDirection = 1;
		else if (aDpadDown)
			aDirection = 2;
		else
			aDirection = 3;
	}
	else
	{
		const float aMagnitude = std::max(std::abs(aX), std::abs(aY));
		if (mGamepadStickDirection < 0)
		{
			if (aMagnitude >= 0.55f)
			{
				if (std::abs(aX) >= std::abs(aY))
					mGamepadStickDirection = aX > 0.0f ? 1 : 3;
				else
					mGamepadStickDirection = aY > 0.0f ? 0 : 2;
			}
		}
		else if (aMagnitude <= 0.35f)
		{
			mGamepadStickDirection = -1;
		}
		else if (aMagnitude >= 0.55f)
		{
			if (std::abs(aX) >= std::abs(aY))
				mGamepadStickDirection = aX > 0.0f ? 1 : 3;
			else
				mGamepadStickDirection = aY > 0.0f ? 0 : 2;
		}
		aDirection = mGamepadStickDirection;
	}

	if (aDirection >= 0)
	{
		const uint32_t aNow = PlatformGetTicks();
		bool aMove = false;
		if (aDirection != mGamepadDirection)
		{
			mGamepadDirection = aDirection;
			aMove = true;
			mGamepadNextRepeatTick = aNow + 350;
		}
		else if (static_cast<int32_t>(aNow - mGamepadNextRepeatTick) >= 0)
		{
			aMove = true;
			mGamepadNextRepeatTick = aNow + 120;
		}
		if (aMove)
		{
			switch (aDirection)
			{
				case 0: MoveGamepadSeed(0, -1); break;
				case 1: MoveGamepadSeed(1, 0); break;
				case 2: MoveGamepadSeed(0, 1); break;
				case 3: MoveGamepadSeed(-1, 0); break;
				default: break;
			}
			return;
		}
	}
	else
	{
		mGamepadDirection = -1;
	}

	if (aSouth)
	{
		if (!mGamepadConfirmHeld)
		{
			mGamepadConfirmHeld = true;
			ActivateGamepadSeed();
		}
		return;
	}
	mGamepadConfirmHeld = false;

	if (aEast || aBack)
	{
		if (!mGamepadBackHeld)
		{
			mGamepadBackHeld = true;
			mApp->KillDialog(mId);
		}
		return;
	}
	mGamepadBackHeld = false;
}
