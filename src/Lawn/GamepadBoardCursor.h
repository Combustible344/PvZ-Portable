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

#ifndef PVZP_LAWN_GAMEPADBOARDCURSOR_H
#define PVZP_LAWN_GAMEPADBOARDCURSOR_H

#include <cstdint>
#include <memory>
#include "../ConstEnums.h"

class Board;
class Coin;
class Zombie;

namespace Sexy
{
class Graphics;
class Image;
struct GamepadInputState;
}

// In-level gamepad control: one cursor selects a seed packet in the bank and a
// second cursor selects a lawn cell. The board cursor feeds the existing
// planting/shovel paths; it does not move the logical mouse pointer.
class GamepadBoardCursor
{
public:
	explicit GamepadBoardCursor(Board* theBoard);
	~GamepadBoardCursor();

	// Called after Board::UpdateGame. A null state means gameplay gamepad
	// control is unavailable (no controller, dialog, pause, cutscene, ...).
	void Update(const Sexy::GamepadInputState* theState);
	void Draw(Sexy::Graphics& theGraphics);
	void NotifyMouseInput();
	void SyncCobCannonAim();
	bool IsUsingGamepad() const { return mActive && mUsingGamepad; }
	int GetGridX() const { return mGridX; }
	int GetGridY() const { return mGridY; }

private:
	int ReadNavigationDirection(const Sexy::GamepadInputState& theState);
	void MoveSlot(int theDelta);
	void MoveGrid(int theDirection);
	void PickAndPlant();
	void ShovelAtCursor();
	void UseGardenTool();
	void CycleGardenTool(int theDelta);
	void RefreshGardenTargetHighlight();
	void TryWakeStinky();
	void TryFeedStinkyChocolate();
	void OpenBoardMenu();
	void AutoCollectDrops();
	bool IsZenGarden() const;
	bool IsTreeOfWisdom() const;
	bool IsBeghouled() const;
	bool IsBeghouledTwist() const;
	bool IsZombiquarium() const;
	bool IsRainingSeeds() const;
	bool IsSeedPacketPickupSelection() const;
	bool CanSelectSeedBankSlot() const;
	void HandleBeghouledAction();
	void ClearBeghouledSelection();
	void ActivateSelectedSeedPacket();
	void UseHammerAtCursor();
	void EnsureRainingSeedsSelection();
	void CycleRainingSeedsSelection(int theDelta);
	Coin* GetSelectedRainCoin();
	void EnsureZombiquariumTarget();
	void MoveZombiquariumTarget(int theDirection);
	void FeedZombiquariumTarget();
	Zombie* GetZombiquariumTarget();
	void RefreshCursorVisuals();
	void ClampCursor();
	void GetCellCenter(int& theX, int& theY);
	void GetAnimatedCellCenter(int& theX, int& theY);
	void GetCellSize(int& theWidth, int& theHeight) const;
	void GetCursorBounds(int& theX, int& theY, int& theWidth, int& theHeight);
	void EnsureImages();

	Board* mBoard = nullptr;
	int mSlotIndex = 0;
	int mGridX = 4;
	int mGridY = 2;
	bool mActive = false;
	bool mUsingGamepad = true;
	bool mHasMouseSample = false;
	int mLastMouseX = 0;
	int mLastMouseY = 0;
	bool mSuppressUntilNeutral = false;
	bool mLeftBumperHeld = false;
	bool mRightBumperHeld = false;
	bool mLeftTriggerHeld = false;
	bool mRightTriggerHeld = false;
	bool mConfirmHeld = false;
	bool mShovelHeld = false;
	bool mStartHeld = false;
	bool mBackHeld = false;
	bool mWestHeld = false;
	bool mNorthHeld = false;
	GameObjectType mGardenTool = GameObjectType::OBJECT_TYPE_WATERING_CAN;
	int mActiveDirection = -1;
	int mStickDirection = -1;
	uint32_t mNextRepeatTick = 0;
	uint32_t mGridMoveAnimStart = 0;
	int mGridMoveAnimOffsetX = 0;
	int mGridMoveAnimOffsetY = 0;
	uint32_t mPlantAnimStart = 0;
	uint32_t mShovelHoldStart = 0;
	bool mShovelDigTriggered = false;
	int mBeghouledSourceX = -1;
	int mBeghouledSourceY = -1;
	ZombieID mZombiquariumTargetId = ZOMBIEID_NULL;
	CoinID mRainSelectedCoinId = COINID_NULL;
	std::unique_ptr<Sexy::Image> mSlotFrameImage;
	std::unique_ptr<Sexy::Image> mBoardFrameImage;
	std::unique_ptr<Sexy::Image> mLetterPImage;
	std::unique_ptr<Sexy::Image> mDigit1Image;
	std::unique_ptr<Sexy::Image> mArrowImage;
};

#endif // PVZP_LAWN_GAMEPADBOARDCURSOR_H
