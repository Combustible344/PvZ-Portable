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

#include "GamepadBoardCursor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>

#include "Board.h"
#include "Challenge.h"
#include "Coin.h"
#include "CursorObject.h"
#include "GamepadBoardCursorAssets.inl"
#include "Plant.h"
#include "SeedPacket.h"
#include "Widget/GameButton.h"
#include "ZenGarden.h"
#include "../LawnApp.h"
#include "../Resources.h"
#include "graphics/Graphics.h"
#include "graphics/MemoryImage.h"
#include "platform/Gamepad.h"
#include "platform/Platform.h"
#include "widget/WidgetManager.h"

using namespace Sexy;

namespace
{

constexpr float kStickPressThreshold = 0.55f;
constexpr float kStickReleaseThreshold = 0.35f;
constexpr uint32_t kNavigationRepeatDelayMs = 350;
constexpr uint32_t kNavigationRepeatIntervalMs = 120;
constexpr uint32_t kGridMoveAnimationMs = 90;
constexpr uint32_t kPlantAnimationMs = 190;
constexpr uint32_t kShovelHoldDelayMs = 350;
constexpr std::array<GameObjectType, 8> kGardenTools = {
	GameObjectType::OBJECT_TYPE_WATERING_CAN,
	GameObjectType::OBJECT_TYPE_FERTILIZER,
	GameObjectType::OBJECT_TYPE_BUG_SPRAY,
	GameObjectType::OBJECT_TYPE_PHONOGRAPH,
	GameObjectType::OBJECT_TYPE_CHOCOLATE,
	GameObjectType::OBJECT_TYPE_GLOVE,
	GameObjectType::OBJECT_TYPE_MONEY_SIGN,
	GameObjectType::OBJECT_TYPE_WHEELBARROW,
};

enum BoardDirection
{
	BOARD_UP = 0,
	BOARD_RIGHT,
	BOARD_DOWN,
	BOARD_LEFT,
};

bool IsSlotFrameValid(const Board* theBoard, int theSlotIndex)
{
	return theBoard != nullptr && theBoard->mSeedBank != nullptr
		&& theSlotIndex >= 0 && theSlotIndex < theBoard->mSeedBank->mNumPackets
		&& theBoard->mSeedBank->mSeedPackets[theSlotIndex].mPacketType != SeedType::SEED_NONE;
}

} // namespace

GamepadBoardCursor::GamepadBoardCursor(Board* theBoard)
	: mBoard(theBoard)
{
}

GamepadBoardCursor::~GamepadBoardCursor() = default;

void GamepadBoardCursor::NotifyMouseInput()
{
	mUsingGamepad = false;
}

void GamepadBoardCursor::SyncCobCannonAim()
{
	if (mBoard == nullptr || mBoard->mCursorObject == nullptr || !mActive || !mUsingGamepad)
		return;
	if (mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_COBCANNON_TARGET)
		return;

	// CursorObject::Draw reads mPrevMouseX/Y for its draw gate. Board::Update
	// writes the real mouse into these just before this call, so overwrite
	// them with the same animated aim point used by the crosshair sprite.
	int aPixelX;
	int aPixelY;
	GetAnimatedCellCenter(aPixelX, aPixelY);
	mBoard->mPrevMouseX = aPixelX;
	mBoard->mPrevMouseY = aPixelY;
}

bool GamepadBoardCursor::IsZenGarden() const
{
	return mBoard != nullptr && mBoard->mApp != nullptr
		&& mBoard->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_ZEN_GARDEN;
}

bool GamepadBoardCursor::IsTreeOfWisdom() const
{
	return mBoard != nullptr && mBoard->mApp != nullptr
		&& mBoard->mApp->mGameMode == GameMode::GAMEMODE_TREE_OF_WISDOM;
}

void GamepadBoardCursor::AutoCollectDrops()
{
	if (mBoard == nullptr)
		return;

	for (Coin* aCoin : mBoard->mCoins)
	{
		if (aCoin == nullptr || aCoin->mDead || aCoin->mIsBeingCollected)
			continue;
		// Reuse the click path so the collect animation, sun value and score
		// handling stay in the original Coin implementation.
		aCoin->MouseDown(0, 0, 1);
	}
}

void GamepadBoardCursor::ClampCursor()
{
	if (mBoard == nullptr)
		return;

	const int aNumPackets = mBoard->mSeedBank ? mBoard->mSeedBank->mNumPackets : 0;
	if (aNumPackets <= 0)
		mSlotIndex = 0;
	else
		mSlotIndex = std::clamp(mSlotIndex, 0, aNumPackets - 1);

	if (IsTreeOfWisdom())
	{
		// Tree of Wisdom has one target (the tree) and no lawn grid.
	}
	else if (IsZenGarden())
	{
		if (mBoard->mApp->mZenGarden == nullptr)
			return;
		const auto aGrids = mBoard->mApp->mZenGarden->GetSpecialGridPlacements();
		const bool aValid = std::any_of(aGrids.begin(), aGrids.end(), [this](const SpecialGridPlacement& aGrid)
		{
			return aGrid.mGridX == mGridX && aGrid.mGridY == mGridY;
		});
		if (!aValid && !aGrids.empty())
		{
			mGridX = aGrids.front().mGridX;
			mGridY = aGrids.front().mGridY;
		}
	}
	else
	{
		mGridX = std::clamp(mGridX, 0, MAX_GRID_SIZE_X - 1);
		const int aLastRow = mBoard->StageHas6Rows() ? MAX_GRID_SIZE_Y - 1 : MAX_GRID_SIZE_Y - 2;
		mGridY = std::clamp(mGridY, 0, aLastRow);
	}
}

void GamepadBoardCursor::GetCellSize(int& theWidth, int& theHeight) const
{
	theWidth = 80;
	theHeight = IsZenGarden() || mBoard->StageHasPool() || mBoard->StageHasRoof() ? 85 : 100;
}

void GamepadBoardCursor::GetCellCenter(int& theX, int& theY) const
{
	int aWidth;
	int aHeight;
	int aX;
	int aY;
	GetCursorBounds(aX, aY, aWidth, aHeight);
	theX = aX + aWidth / 2;
	theY = aY + aHeight / 2;
}

void GamepadBoardCursor::GetAnimatedCellCenter(int& theX, int& theY) const
{
	GetCellCenter(theX, theY);
	if (mGridMoveAnimStart == 0)
		return;

	const uint32_t aElapsed = PlatformGetTicks() - mGridMoveAnimStart;
	if (aElapsed >= kGridMoveAnimationMs)
		return;

	const float aT = static_cast<float>(aElapsed) / kGridMoveAnimationMs;
	const float aEase = (1.0f - aT) * (1.0f - aT);
	theX += static_cast<int>(std::lround(mGridMoveAnimOffsetX * aEase));
	theY += static_cast<int>(std::lround(mGridMoveAnimOffsetY * aEase));
}

void GamepadBoardCursor::GetCursorBounds(int& theX, int& theY, int& theWidth, int& theHeight) const
{
	if (IsTreeOfWisdom() && mBoard->mChallenge != nullptr)
	{
		const int aTreeSize = mBoard->mChallenge->TreeOfWisdomGetSize();
		if (aTreeSize <= 1)
		{
			// The raw hit box is much taller than the little sapling. Keep
			// the same centre/bottom but shift the top down and tighten the
			// frame so it hugs the visible tree more naturally.
			theX = 325; theY = 300; theWidth = 150; theHeight = 150;
		}
		else if (aTreeSize < 7)
		{
			theX = 290; theY = 255; theWidth = 205; theHeight = 195;
		}
		else if (aTreeSize < 12)
		{
			theX = 290; theY = 215; theWidth = 205; theHeight = 225;
		}
		else
		{
			theX = 280; theY = 155; theWidth = 225; theHeight = 305;
		}
		return;
	}

	GetCellSize(theWidth, theHeight);
	theX = mBoard->GridToPixelX(mGridX, mGridY);
	theY = mBoard->GridToPixelY(mGridX, mGridY);
}

int GamepadBoardCursor::ReadNavigationDirection(const GamepadState& theState)
{
	const bool aDpadUp = theState.buttons[GamepadButtonIndex(GamepadButton::DpadUp)];
	const bool aDpadDown = theState.buttons[GamepadButtonIndex(GamepadButton::DpadDown)];
	const bool aDpadLeft = theState.buttons[GamepadButtonIndex(GamepadButton::DpadLeft)];
	const bool aDpadRight = theState.buttons[GamepadButtonIndex(GamepadButton::DpadRight)];
	if (aDpadUp || aDpadDown || aDpadLeft || aDpadRight)
	{
		mStickDirection = -1;
		if (aDpadUp)
			return BOARD_UP;
		if (aDpadRight)
			return BOARD_RIGHT;
		if (aDpadDown)
			return BOARD_DOWN;
		return BOARD_LEFT;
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
		mStickDirection = aX > 0.0f ? BOARD_RIGHT : BOARD_LEFT;
	else
		mStickDirection = aY > 0.0f ? BOARD_UP : BOARD_DOWN;
	return mStickDirection;
}

void GamepadBoardCursor::MoveSlot(int theDelta)
{
	if (mBoard == nullptr || mBoard->mSeedBank == nullptr)
		return;

	const int aNumPackets = mBoard->mSeedBank->mNumPackets;
	if (aNumPackets <= 0)
		return;

	if (mBoard->mCursorObject != nullptr
		&& mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_BANK)
	{
		// Changing the selected packet puts a held seed back before moving the
		// slot cursor; otherwise the cursor would point at a different packet
		// than the one being carried.
		mBoard->RefreshSeedPacketFromCursor();
	}

	int aNext = (mSlotIndex + theDelta) % aNumPackets;
	if (aNext < 0)
		aNext += aNumPackets;
	mSlotIndex = aNext;
}

void GamepadBoardCursor::MoveGrid(int theDirection)
{
	const int aOldX = mBoard->GridToPixelX(mGridX, mGridY);
	const int aOldY = mBoard->GridToPixelY(mGridX, mGridY);

	if (IsTreeOfWisdom())
		return;

	if (IsZenGarden() && mBoard->mApp->mZenGarden != nullptr)
	{
		// Mushroom and Aquarium gardens have eight scattered special
		// placements, not a rectangular grid. Move to the nearest placement in
		// the requested on-screen direction instead of adding to grid indices.
		const auto aGrids = mBoard->mApp->mZenGarden->GetSpecialGridPlacements();
		int aCurrent = -1;
		for (int i = 0; i < static_cast<int>(aGrids.size()); ++i)
		{
			if (aGrids[i].mGridX == mGridX && aGrids[i].mGridY == mGridY)
			{
				aCurrent = i;
				break;
			}
		}
		if (aCurrent < 0)
		{
			ClampCursor();
			return;
		}

		const double aCurrentX = aGrids[aCurrent].mPixelX + 40.0;
		const double aCurrentY = aGrids[aCurrent].mPixelY + 42.5;
		int aBest = -1;
		double aBestScore = 0.0;
		for (int i = 0; i < static_cast<int>(aGrids.size()); ++i)
		{
			if (i == aCurrent)
				continue;
			const double aDx = aGrids[i].mPixelX + 40.0 - aCurrentX;
			const double aDy = aGrids[i].mPixelY + 42.5 - aCurrentY;
			double aPrimary = 0.0;
			double aPerpendicular = 0.0;
			switch (theDirection)
			{
				case BOARD_UP: aPrimary = -aDy; aPerpendicular = std::abs(aDx); break;
				case BOARD_RIGHT: aPrimary = aDx; aPerpendicular = std::abs(aDy); break;
				case BOARD_DOWN: aPrimary = aDy; aPerpendicular = std::abs(aDx); break;
				case BOARD_LEFT: aPrimary = -aDx; aPerpendicular = std::abs(aDy); break;
				default: break;
			}
			if (aPrimary <= 0.0 || aPerpendicular > aPrimary * 1.1 + 48.0)
				continue;
			const double aScore = aPrimary + aPerpendicular * (aPerpendicular < 48.0 ? 0.5 : 2.0);
			if (aBest < 0 || aScore < aBestScore)
			{
				aBest = i;
				aBestScore = aScore;
			}
		}
		if (aBest < 0)
			return;
		mGridX = aGrids[aBest].mGridX;
		mGridY = aGrids[aBest].mGridY;
	}
	else
	{
		switch (theDirection)
		{
			case BOARD_UP:
				--mGridY;
				break;
			case BOARD_RIGHT:
				++mGridX;
				break;
			case BOARD_DOWN:
				++mGridY;
				break;
			case BOARD_LEFT:
				--mGridX;
				break;
			default:
				break;
		}
		ClampCursor();
	}

	const int aNewX = mBoard->GridToPixelX(mGridX, mGridY);
	const int aNewY = mBoard->GridToPixelY(mGridX, mGridY);
	if (aNewX != aOldX || aNewY != aOldY)
	{
		mGridMoveAnimStart = PlatformGetTicks();
		mGridMoveAnimOffsetX = aOldX - aNewX;
		mGridMoveAnimOffsetY = aOldY - aNewY;
	}
}

void GamepadBoardCursor::PickAndPlant()
{
	if (mBoard == nullptr || mBoard->mCursorObject == nullptr)
		return;

	if (mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_COBCANNON_TARGET)
	{
		int aPixelX;
		int aPixelY;
		GetCellCenter(aPixelX, aPixelY);
		mBoard->MouseDownCobcannonFire(aPixelX, aPixelY, 1);
		return;
	}

	if (!mBoard->IsPlantInCursor())
	{
		if (mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_NORMAL)
			return;

		int aTargetX;
		int aTargetY;
		GetCellCenter(aTargetX, aTargetY);
		Plant* aCobCannon = mBoard->ToolHitTest(aTargetX, aTargetY);
		if (aCobCannon != nullptr && aCobCannon->mState == PlantState::STATE_COBCANNON_READY)
		{
			// Match Plant::MouseDown: enter the cob-cannon target cursor and
			// arm its 30-tick guard. The next South/A call fires at the current
			// gamepad cell through MouseDownCobcannonFire.
			aCobCannon->MouseDown(aTargetX, aTargetY, 1);
			return;
		}

		if (mBoard->mSeedBank == nullptr
			|| mSlotIndex < 0 || mSlotIndex >= mBoard->mSeedBank->mNumPackets)
			return;

		SeedPacket& aPacket = mBoard->mSeedBank->mSeedPackets[mSlotIndex];
		if (aPacket.mPacketType == SeedType::SEED_NONE)
			return;

		// This is the same pickup path as clicking the packet: it handles
		// cooldowns, sun cost, quest requirements, tutorial state and sounds.
		aPacket.MouseDown(0, 0, 1);
		if (!mBoard->IsPlantInCursor())
			return;
	}

	int aPixelX;
	int aPixelY;
	GetCellCenter(aPixelX, aPixelY);
	// MouseDownWithPlant consumes the held seed, charges sun, runs all planting
	// placement checks and keeps the cursor held when the cell is invalid.
	mBoard->MouseDownWithPlant(aPixelX, aPixelY, 1);
	if (!mBoard->IsPlantInCursor())
		mPlantAnimStart = PlatformGetTicks();
}

void GamepadBoardCursor::ShovelAtCursor()
{
	if (mBoard == nullptr || mBoard->mCursorObject == nullptr)
		return;

	if (mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_BANK)
		mBoard->RefreshSeedPacketFromCursor();

	if (mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_NORMAL
		|| !mBoard->mShowShovel || !mBoard->CanInteractWithBoardButtons())
		return;

	// Shortcut the shovel-icon click and target-cell click into one gamepad B
	// press, still using the game's own shovel pickup and tool-use paths.
	mBoard->PickUpTool(GameObjectType::OBJECT_TYPE_SHOVEL);
	if (mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_SHOVEL)
		return;

	int aPixelX;
	int aPixelY;
	GetCellCenter(aPixelX, aPixelY);
	mBoard->MouseDownWithTool(aPixelX, aPixelY, 1, CursorType::CURSOR_TYPE_SHOVEL);
}

void GamepadBoardCursor::UseGardenTool()
{
	if ((!IsZenGarden() && !IsTreeOfWisdom()) || mBoard == nullptr || mBoard->mCursorObject == nullptr)
		return;

	if (IsTreeOfWisdom())
	{
		if (mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_NORMAL)
			mBoard->PickUpTool(GameObjectType::OBJECT_TYPE_TREE_FOOD);
		if (mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_TREE_FOOD)
			return;
		int aPixelX;
		int aPixelY;
		GetCellCenter(aPixelX, aPixelY);
		mBoard->MouseDownWithTool(aPixelX, aPixelY, 1, CursorType::CURSOR_TYPE_TREE_FOOD);
		return;
	}

	CursorType aCursorType = mBoard->mCursorObject->mCursorType;
	if (aCursorType == CursorType::CURSOR_TYPE_NORMAL)
	{
		// The first A press picks up the currently selected garden tool; the
		// same press then applies it at the focused cell. This saves a button
		// press compared with the two mouse clicks and keeps tutorial state
		// updates in the original PickUpTool path.
		mBoard->PickUpTool(mGardenTool);
		aCursorType = mBoard->mCursorObject->mCursorType;
	}

	if (aCursorType == CursorType::CURSOR_TYPE_NORMAL)
		return;

	// Feeding tools (watering can, fertilizer, bug spray, phonograph,
	// chocolate) locate their target through Plant::mHighlighted. That flag is
	// normally set from real mouse coordinates, which the gamepad cursor does
	// not move, so set it from the focused Garden cell first.
	RefreshGardenTargetHighlight();

	int aPixelX;
	int aPixelY;
	GetCellCenter(aPixelX, aPixelY);
	mBoard->MouseDownWithTool(aPixelX, aPixelY, 1, aCursorType);
}

void GamepadBoardCursor::CycleGardenTool(int theDelta)
{
	if (!IsZenGarden() || mBoard == nullptr || mBoard->mCursorObject == nullptr)
		return;

	int aIndex = 0;
	for (int i = 0; i < static_cast<int>(kGardenTools.size()); ++i)
	{
		if (kGardenTools[i] == mGardenTool)
		{
			aIndex = i;
			break;
		}
	}

	const int aCount = static_cast<int>(kGardenTools.size());
	aIndex = (aIndex + theDelta) % aCount;
	if (aIndex < 0)
		aIndex += aCount;
	mGardenTool = kGardenTools[aIndex];

	// Show the newly chosen tool immediately. ClearCursor makes PickUpTool safe
	// when a glove/wheelbarrow was carrying a plant or another tool was active.
	mBoard->ClearCursor();
	mBoard->PickUpTool(mGardenTool);
	mBoard->mApp->PlaySample(SOUND_TAP);
}

void GamepadBoardCursor::RefreshGardenTargetHighlight()
{
	if (mBoard == nullptr || !IsZenGarden())
		return;

	for (Plant* aPlant : mBoard->mPlants)
	{
		if (aPlant != nullptr && !aPlant->mDead)
			aPlant->mHighlighted = false;
	}

	const CursorType aCursorType = mBoard->mCursorObject != nullptr
		? mBoard->mCursorObject->mCursorType : CursorType::CURSOR_TYPE_NORMAL;
	if (aCursorType == CursorType::CURSOR_TYPE_WATERING_CAN
		|| aCursorType == CursorType::CURSOR_TYPE_FERTILIZER
		|| aCursorType == CursorType::CURSOR_TYPE_BUG_SPRAY
		|| aCursorType == CursorType::CURSOR_TYPE_PHONOGRAPH
		|| aCursorType == CursorType::CURSOR_TYPE_CHOCOLATE
		|| aCursorType == CursorType::CURSOR_TYPE_GLOVE
		|| aCursorType == CursorType::CURSOR_TYPE_MONEY_SIGN
		|| (aCursorType == CursorType::CURSOR_TYPE_WHEEELBARROW
			&& mBoard->mApp->mZenGarden != nullptr
			&& mBoard->mApp->mZenGarden->GetPottedPlantInWheelbarrow() == nullptr))
	{
		Plant* aPlant = mBoard->GetTopPlantAt(mGridX, mGridY, PlantPriority::TOPPLANT_ZEN_TOOL_ORDER);
		if (aPlant != nullptr)
			aPlant->mHighlighted = true;
	}
}

void GamepadBoardCursor::OpenBoardMenu()
{
	if (mBoard == nullptr || mBoard->mApp == nullptr || !mBoard->CanInteractWithBoardButtons())
		return;

	mBoard->ClearCursor();
	// Gamepad::Update runs inside Board::Update, so don't call DoBackToMain
	// synchronously here: that destroys the Board whose Update is still on the
	// stack. The Options dialog is also reachable with Escape in every mode.
	mBoard->mApp->PlaySample(SOUND_PAUSE);
	mBoard->mApp->DoNewOptions(false);
}

void GamepadBoardCursor::RefreshCursorVisuals()
{
	if (mBoard == nullptr || mBoard->mCursorObject == nullptr || mBoard->mCursorPreview == nullptr)
		return;

	ClampCursor();

	CursorPreview* aPreview = mBoard->mCursorPreview.get();
	aPreview->mGridX = mGridX;
	aPreview->mGridY = mGridY;

	const SeedType aSeedType = mBoard->GetSeedTypeInCursor();
	if (mBoard->IsPlantInCursor() && mBoard->CanPlantAt(mGridX, mGridY, aSeedType) == PlantingReason::PLANTING_OK)
	{
		aPreview->mX = mBoard->GridToPixelX(mGridX, mGridY);
		aPreview->mY = mBoard->GridToPixelY(mGridX, mGridY);
		aPreview->mVisible = true;
	}
	else
	{
		aPreview->mVisible = false;
	}

	const CursorType aCursorType = mBoard->mCursorObject->mCursorType;
	const bool aGardenToolCursor = IsZenGarden()
		&& (aCursorType == CursorType::CURSOR_TYPE_WATERING_CAN
			|| aCursorType == CursorType::CURSOR_TYPE_FERTILIZER
			|| aCursorType == CursorType::CURSOR_TYPE_BUG_SPRAY
			|| aCursorType == CursorType::CURSOR_TYPE_PHONOGRAPH
			|| aCursorType == CursorType::CURSOR_TYPE_CHOCOLATE
			|| aCursorType == CursorType::CURSOR_TYPE_GLOVE
			|| aCursorType == CursorType::CURSOR_TYPE_MONEY_SIGN
			|| aCursorType == CursorType::CURSOR_TYPE_WHEEELBARROW)
		|| (IsTreeOfWisdom() && aCursorType == CursorType::CURSOR_TYPE_TREE_FOOD);
	const bool aCobCannonTarget = aCursorType == CursorType::CURSOR_TYPE_COBCANNON_TARGET;
	if (mBoard->IsPlantInCursor() || aGardenToolCursor || aCobCannonTarget)
	{
		int aPixelX;
		int aPixelY;
		GetCellCenter(aPixelX, aPixelY);
		mBoard->mCursorObject->mVisible = true;
		if (aCobCannonTarget)
		{
			// Keep the same visual anchor the mouse uses, but follow the
			// board cursor's 90 ms grid-slide animation so the crosshair
			// does not jump ahead of (or trail behind) the cursor bracket.
			GetAnimatedCellCenter(aPixelX, aPixelY);
		}
		mBoard->mCursorObject->mX = aPixelX - 25;
		mBoard->mCursorObject->mY = aPixelY - 35;
	}

	if (IsZenGarden())
		RefreshGardenTargetHighlight();
}

void GamepadBoardCursor::Update(const GamepadState* theState)
{
	if (mBoard == nullptr || mBoard->mApp == nullptr)
		return;

	if (theState == nullptr)
	{
		mActive = false;
		mSuppressUntilNeutral = false;
		mLeftBumperHeld = false;
		mRightBumperHeld = false;
		mConfirmHeld = false;
		mShovelHeld = false;
		mShovelDigTriggered = false;
		mStartHeld = false;
		mBackHeld = false;
		mWestHeld = false;
		mNorthHeld = false;
		mActiveDirection = -1;
		mStickDirection = -1;
		return;
	}

	if (!mActive)
	{
		mActive = true;
		mSuppressUntilNeutral = true;
		mLeftBumperHeld = false;
		mRightBumperHeld = false;
		mConfirmHeld = false;
		mShovelHeld = false;
		mShovelDigTriggered = false;
		mStartHeld = false;
		mBackHeld = false;
		mWestHeld = false;
		mNorthHeld = false;
		mActiveDirection = -1;
		mStickDirection = -1;
	}

	if (mBoard->mApp->mWidgetManager != nullptr)
	{
		const int aMouseX = mBoard->mApp->mWidgetManager->mLastMouseX;
		const int aMouseY = mBoard->mApp->mWidgetManager->mLastMouseY;
		if (!mHasMouseSample)
		{
			mHasMouseSample = true;
			mLastMouseX = aMouseX;
			mLastMouseY = aMouseY;
		}
		else if (aMouseX != mLastMouseX || aMouseY != mLastMouseY
			|| mBoard->mApp->mWidgetManager->mDownButtons != 0)
		{
			// Mouse and gamepad are both always live. Switching is purely
			// visual: whichever device was used last owns the cursor overlay.
			mUsingGamepad = false;
			mLastMouseX = aMouseX;
			mLastMouseY = aMouseY;
		}
	}

	ClampCursor();

	// Keep the slot cursor in sync if a seed was picked up or dropped through
	// another input path (for example the mouse).
	if (mBoard->mCursorObject != nullptr
		&& mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_BANK)
	{
		const int aIndex = mBoard->mCursorObject->mSeedBankIndex;
		if (IsSlotFrameValid(mBoard, aIndex))
			mSlotIndex = aIndex;
	}

	const bool aSouth = theState->buttons[GamepadButtonIndex(GamepadButton::South)];
	const bool aEast = theState->buttons[GamepadButtonIndex(GamepadButton::East)];
	const bool aLeftBumper = theState->buttons[GamepadButtonIndex(GamepadButton::LeftBumper)]
		|| theState->triggers[GamepadTriggerIndex(GamepadTrigger::Left)] > 0.5f;
	const bool aRightBumper = theState->buttons[GamepadButtonIndex(GamepadButton::RightBumper)]
		|| theState->triggers[GamepadTriggerIndex(GamepadTrigger::Right)] > 0.5f;
	const bool aStart = theState->buttons[GamepadButtonIndex(GamepadButton::Start)];
	const bool aBack = theState->buttons[GamepadButtonIndex(GamepadButton::Back)];
	const bool aWest = theState->buttons[GamepadButtonIndex(GamepadButton::West)];
	const bool aNorth = theState->buttons[GamepadButtonIndex(GamepadButton::North)];
	const float aX = theState->axes[GamepadAxisIndex(GamepadAxis::LeftX)];
	const float aY = theState->axes[GamepadAxisIndex(GamepadAxis::LeftY)];
	const bool aDpadUp = theState->buttons[GamepadButtonIndex(GamepadButton::DpadUp)];
	const bool aDpadDown = theState->buttons[GamepadButtonIndex(GamepadButton::DpadDown)];
	const bool aDpadLeft = theState->buttons[GamepadButtonIndex(GamepadButton::DpadLeft)];
	const bool aDpadRight = theState->buttons[GamepadButtonIndex(GamepadButton::DpadRight)];
	const float aStickMagnitude = std::max(std::abs(aX), std::abs(aY));
	const bool aGamepadIntent = aSouth || aEast || aStart || aBack || aLeftBumper || aRightBumper
		|| aWest || aNorth
		|| aDpadUp || aDpadDown || aDpadLeft || aDpadRight
		|| aStickMagnitude >= kStickPressThreshold;
	const bool aNeutral = !aSouth && !aEast && !aStart && !aBack && !aLeftBumper && !aRightBumper
		&& !aWest && !aNorth
		&& !aDpadUp && !aDpadDown && !aDpadLeft && !aDpadRight
		&& aStickMagnitude <= kStickReleaseThreshold;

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
			return;
		}
	}

	if (aGamepadIntent)
		mUsingGamepad = true;
	if (mUsingGamepad)
		AutoCollectDrops();

	if (aBack)
	{
		if (!mBackHeld)
		{
			mBackHeld = true;
			if (mBoard->CanInteractWithBoardButtons() && mBoard->mMenuButton != nullptr
				&& !mBoard->mMenuButton->mDisabled && !mBoard->mMenuButton->mBtnNoDraw)
				OpenBoardMenu();
			return;
		}
	}
	else
	{
		mBackHeld = false;
	}

	const bool aWestPressed = aWest && !mWestHeld;
	const bool aNorthPressed = aNorth && !mNorthHeld;
	mWestHeld = aWest;
	mNorthHeld = aNorth;

	const bool aGardenBackdrop = mBoard->mBackground == BackgroundType::BACKGROUND_GREENHOUSE
		|| mBoard->mBackground == BackgroundType::BACKGROUND_MUSHROOM_GARDEN
		|| mBoard->mBackground == BackgroundType::BACKGROUND_ZOMBIQUARIUM;
	const bool aZenGardenScene = IsZenGarden() || (!IsTreeOfWisdom() && aGardenBackdrop);
	if (aZenGardenScene && aWestPressed)
	{
		// X is the Garden shop shortcut, matching X = Shop in the seed chooser.
		if (mBoard->mApp->mZenGarden != nullptr)
			mBoard->mApp->mZenGarden->OpenStore();
		return;
	}

	if (IsTreeOfWisdom() && aWestPressed)
	{
		// Tree of Wisdom has its own Store entry path: it tears down the
		// Tree scene and opens the ZEN2 page of the same shop dialog.
		if (mBoard->mChallenge != nullptr)
			mBoard->mChallenge->TreeOfWisdomOpenStore();
		return;
	}

	if (IsZenGarden() && aNorthPressed)
	{
		// Y moves to the next unlocked garden scene.
		if (mBoard->mApp->mZenGarden != nullptr
			&& mBoard->CanUseGameObject(GameObjectType::OBJECT_TYPE_NEXT_GARDEN))
			mBoard->mApp->mZenGarden->GotoNextGarden();
		else
			mBoard->mApp->PlaySample(SOUND_BUZZER);
		return;
	}

	if (IsTreeOfWisdom() && aNorthPressed)
	{
		// Y wraps from the Tree of Wisdom back to the main Garden scene.
		if (mBoard->mChallenge != nullptr)
			mBoard->mChallenge->TreeOfWisdomNextGarden();
		return;
	}

	int aSlotDelta = 0;
	if (aLeftBumper != mLeftBumperHeld)
	{
		mLeftBumperHeld = aLeftBumper;
		if (aLeftBumper)
			--aSlotDelta;
	}
	if (aRightBumper != mRightBumperHeld)
	{
		mRightBumperHeld = aRightBumper;
		if (aRightBumper)
			++aSlotDelta;
	}
	if (aSlotDelta != 0)
	{
		if (IsZenGarden())
		{
			CycleGardenTool(aSlotDelta);
			RefreshCursorVisuals();
			return;
		}
		if (IsTreeOfWisdom())
		{
			// Tree of Wisdom has a single top-slot item: Tree Food. Pick it
			// up with either shoulder/trigger so South/A can feed the tree
			// through TreeOfWisdomTool.
			mBoard->PickUpTool(GameObjectType::OBJECT_TYPE_TREE_FOOD);
			RefreshCursorVisuals();
			return;
		}
		MoveSlot(aSlotDelta);
		RefreshCursorVisuals();
		return;
	}

	const int aDirection = ReadNavigationDirection(*theState);
	const uint32_t aNow = PlatformGetTicks();
	if (aDirection >= 0)
	{
		if (aDirection != mActiveDirection)
		{
			mActiveDirection = aDirection;
			MoveGrid(aDirection);
			mNextRepeatTick = aNow + kNavigationRepeatDelayMs;
			RefreshCursorVisuals();
			return;
		}
		if (static_cast<int32_t>(aNow - mNextRepeatTick) >= 0)
		{
			MoveGrid(aDirection);
			mNextRepeatTick = aNow + kNavigationRepeatIntervalMs;
			RefreshCursorVisuals();
			return;
		}
	}
	else
	{
		mActiveDirection = -1;
	}

	if (aSouth)
	{
		if (!mConfirmHeld)
		{
			mConfirmHeld = true;
			if ((IsZenGarden() || IsTreeOfWisdom()) && !mBoard->IsPlantInCursor())
				UseGardenTool();
			else
				PickAndPlant();
			RefreshCursorVisuals();
			return;
		}
	}
	else
	{
		mConfirmHeld = false;
	}

	if (aEast && mBoard->mCursorObject != nullptr
		&& mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_COBCANNON_TARGET)
	{
		// B cancels cob-cannon aiming instead of starting a shovel hold.
		if (!mShovelHeld)
		{
			mShovelHeld = true;
			mShovelDigTriggered = true;
			mBoard->ClearCursor();
			RefreshCursorVisuals();
		}
		return;
	}

	if (aEast)
	{
		if (!mShovelHeld)
		{
			mShovelHeld = true;
			mShovelDigTriggered = false;
			if (IsZenGarden() || IsTreeOfWisdom())
			{
				if (mBoard->mCursorObject != nullptr
					&& mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_NORMAL)
				{
					mBoard->ClearCursor();
					RefreshCursorVisuals();
				}
				else
				{
					OpenBoardMenu();
				}
				return;
			}
			if (mBoard->mShowShovel && mBoard->CanInteractWithBoardButtons())
				mShovelHoldStart = PlatformGetTicks();
			else
				mShovelDigTriggered = true;
			RefreshCursorVisuals();
			return;
		}

		if (!IsZenGarden() && !IsTreeOfWisdom() && !mShovelDigTriggered
			&& PlatformGetTicks() - mShovelHoldStart >= kShovelHoldDelayMs)
		{
			// B is now a dig command rather than an instant click. Keep the
			// button held until the short charge completes, then reuse the
			// normal shovel pickup and cell-click path once.
			mShovelDigTriggered = true;
			ShovelAtCursor();
			mPlantAnimStart = PlatformGetTicks();
			RefreshCursorVisuals();
		}
		return;
	}
	else
	{
		mShovelHeld = false;
		mShovelDigTriggered = false;
	}

	if (aStart)
	{
		if (!mStartHeld)
		{
			mStartHeld = true;
			OpenBoardMenu();
			return;
		}
	}
	else
	{
		mStartHeld = false;
	}

	if (mUsingGamepad)
		RefreshCursorVisuals();
}

void GamepadBoardCursor::EnsureImages()
{
	if (mBoard == nullptr || mBoard->mApp == nullptr)
		return;

	if (mSlotFrameImage == nullptr)
	{
		std::array<uint32_t, static_cast<size_t>(kGamepadSlotFrameWidth) * kGamepadSlotFrameHeight> aPixels{};
		std::copy_n(kGamepadSlotFramePixels, aPixels.size(), aPixels.begin());
		auto aImage = std::make_unique<MemoryImage>(mBoard->mApp);
		aImage->SetImageMode(true, true);
		aImage->SetBits(aPixels.data(), kGamepadSlotFrameWidth, kGamepadSlotFrameHeight, true);
		mSlotFrameImage = std::move(aImage);
	}

	if (mBoardFrameImage == nullptr)
	{
		std::array<uint32_t, static_cast<size_t>(kGamepadBoardFrameWidth) * kGamepadBoardFrameHeight> aPixels{};
		std::copy_n(kGamepadBoardFramePixels, aPixels.size(), aPixels.begin());
		auto aImage = std::make_unique<MemoryImage>(mBoard->mApp);
		aImage->SetImageMode(true, true);
		aImage->SetBits(aPixels.data(), kGamepadBoardFrameWidth, kGamepadBoardFrameHeight, true);
		mBoardFrameImage = std::move(aImage);
	}

	if (mLetterPImage == nullptr)
	{
		std::array<uint32_t, static_cast<size_t>(kGamepadCursorLetterPWidth) * kGamepadCursorLetterPHeight> aPixels{};
		std::copy_n(kGamepadCursorLetterPPixels, aPixels.size(), aPixels.begin());
		auto aImage = std::make_unique<MemoryImage>(mBoard->mApp);
		aImage->SetImageMode(true, true);
		aImage->SetBits(aPixels.data(), kGamepadCursorLetterPWidth, kGamepadCursorLetterPHeight, true);
		mLetterPImage = std::move(aImage);
	}

	if (mDigit1Image == nullptr)
	{
		std::array<uint32_t, static_cast<size_t>(kGamepadCursorDigit1Width) * kGamepadCursorDigit1Height> aPixels{};
		std::copy_n(kGamepadCursorDigit1Pixels, aPixels.size(), aPixels.begin());
		auto aImage = std::make_unique<MemoryImage>(mBoard->mApp);
		aImage->SetImageMode(true, true);
		aImage->SetBits(aPixels.data(), kGamepadCursorDigit1Width, kGamepadCursorDigit1Height, true);
		mDigit1Image = std::move(aImage);
	}

	if (mArrowImage == nullptr)
	{
		std::array<uint32_t, static_cast<size_t>(kGamepadCursorArrowWidth) * kGamepadCursorArrowHeight> aPixels{};
		std::copy_n(kGamepadCursorArrowPixels, aPixels.size(), aPixels.begin());
		auto aImage = std::make_unique<MemoryImage>(mBoard->mApp);
		aImage->SetImageMode(true, true);
		aImage->SetBits(aPixels.data(), kGamepadCursorArrowWidth, kGamepadCursorArrowHeight, true);
		mArrowImage = std::move(aImage);
	}
}

void GamepadBoardCursor::Draw(Graphics& theGraphics)
{
	if (!mActive || mBoard == nullptr)
		return;

	EnsureImages();
	const uint32_t aNow = PlatformGetTicks();

	if (mBoardFrameImage != nullptr)
	{
		int aCellWidth;
		int aCellHeight;
		int aX;
		int aY;
		GetCursorBounds(aX, aY, aCellWidth, aCellHeight);
		int aDrawX = aX;
		int aDrawY = aY;
		if (mGridMoveAnimStart != 0)
		{
			const uint32_t aElapsed = aNow - mGridMoveAnimStart;
			if (aElapsed < kGridMoveAnimationMs)
			{
				const float aT = static_cast<float>(aElapsed) / kGridMoveAnimationMs;
				const float aEase = (1.0f - aT) * (1.0f - aT);
				aDrawX += static_cast<int>(std::lround(mGridMoveAnimOffsetX * aEase));
				aDrawY += static_cast<int>(std::lround(mGridMoveAnimOffsetY * aEase));
			}
			else
			{
				mGridMoveAnimStart = 0;
			}
		}

		int aDrawWidth = aCellWidth;
		int aDrawHeight = aCellHeight;
		if (mPlantAnimStart != 0)
		{
			const uint32_t aElapsed = aNow - mPlantAnimStart;
			if (aElapsed < kPlantAnimationMs)
			{
				const float aT = static_cast<float>(aElapsed) / kPlantAnimationMs;
				const float aScale = 1.0f + 0.09f * std::sin(aT * 3.14159265f);
				aDrawWidth = static_cast<int>(std::lround(aCellWidth * aScale));
				aDrawHeight = static_cast<int>(std::lround(aCellHeight * aScale));
			}
			else
			{
				mPlantAnimStart = 0;
			}
		}

		if (!IsZenGarden() && mShovelHeld && !mShovelDigTriggered)
		{
			const uint32_t aElapsed = aNow - mShovelHoldStart;
			if (aElapsed < kShovelHoldDelayMs)
			{
				// A small inward squeeze shows the shovel hold charge before
				// the normal shovel click is delivered.
				const float aHoldT = static_cast<float>(aElapsed) / kShovelHoldDelayMs;
				const float aHoldScale = 1.0f - 0.12f * aHoldT;
				aDrawWidth = static_cast<int>(std::lround(aDrawWidth * aHoldScale));
				aDrawHeight = static_cast<int>(std::lround(aDrawHeight * aHoldScale));
			}
		}

		// The bracket was authored smaller than a lawn cell. Stretch it to the
		// whole cell and draw the P1 composite over its top edge. The label is
		// re-centered for the enlarged bracket; P2 has no in-game cursor yet.
		const int aDrawXCentered = aDrawX - (aDrawWidth - aCellWidth) / 2;
		const int aDrawYCentered = aDrawY - (aDrawHeight - aCellHeight) / 2;
		theGraphics.DrawImage(mBoardFrameImage.get(), aDrawXCentered, aDrawYCentered, aDrawWidth, aDrawHeight);
		if (mLetterPImage != nullptr && mDigit1Image != nullptr && mArrowImage != nullptr)
		{
			const int aLabelX = aDrawX + (aCellWidth - 23) / 2;
			theGraphics.DrawImage(mLetterPImage.get(), aLabelX, aDrawY - 15);
			theGraphics.DrawImage(mDigit1Image.get(), aLabelX + 10, aDrawY - 15);
			// Only the board's P1 pointer continuously bobs. The slot P1 below
			// stays static.
			const float aBouncePhase = static_cast<float>(aNow % 800) / 800.0f;
			const int aBounceY = static_cast<int>(std::lround(std::sin(aBouncePhase * 6.2831853f) * 3.0f));
			theGraphics.DrawImage(mArrowImage.get(), aLabelX + 1, aDrawY + 6 + aBounceY);
		}
	}

	if (mShovelHeld && !mShovelDigTriggered && !IsZenGarden() && !IsTreeOfWisdom()
		&& IMAGE_SHOVEL != nullptr)
	{
		// While B is charging a dig, show the shovel right on the target cell.
		// Treat the shovel like an arrow pointing at 270 degrees: its whole
		// appearance animation is a forward/back oscillation on that line,
		// with no scaling or sideways shake.
		int aCenterX;
		int aCenterY;
		GetCellCenter(aCenterX, aCenterY);
		const uint32_t aElapsed = aNow - mShovelHoldStart;
		const float aTime = static_cast<float>(aElapsed) / 1000.0f;
		const float aThrust = std::sin(aTime * 34.9f) * 9.0f;
		// Screen-space 270-degree unit vector is (cos 270, sin 270) = (0, -1).
		const int aShovelX = aCenterX - IMAGE_SHOVEL->mWidth / 2;
		const int aShovelY = aCenterY - IMAGE_SHOVEL->mHeight / 2
			+ static_cast<int>(std::lround(-aThrust));
		theGraphics.DrawImage(IMAGE_SHOVEL, aShovelX, aShovelY);
	}

	if (mSlotFrameImage != nullptr && mBoard->mSeedBank != nullptr
		&& IsSlotFrameValid(mBoard, mSlotIndex))
	{
		const SeedBank& aBank = *mBoard->mSeedBank;
		const SeedPacket& aPacket = aBank.mSeedPackets[mSlotIndex];
		const int aX = aBank.mX + aPacket.mX + aPacket.mOffsetX - 3;
		const int aY = aBank.mY + aPacket.mY - 3;
		theGraphics.DrawImage(mSlotFrameImage.get(), aX, aY);
		if (mLetterPImage != nullptr && mDigit1Image != nullptr && mArrowImage != nullptr)
		{
			// Shift the combined P1 + pointer down a little after centring it
			// on the top edge, so the top seed bank never clips its top row.
			// Only the board pointer bobs; this slot pointer is static.
			theGraphics.DrawImage(mLetterPImage.get(), aX + 17, aY - 7);
			theGraphics.DrawImage(mDigit1Image.get(), aX + 27, aY - 7);
			theGraphics.DrawImage(mArrowImage.get(), aX + 18, aY + 12);
		}
	}
}
