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
#include "GridItem.h"
#include "Plant.h"
#include "SeedPacket.h"
#include "Widget/GameButton.h"
#include "Zombie.h"
#include "ZenGarden.h"
#include "../LawnApp.h"
#include "../Resources.h"
#include "graphics/Graphics.h"
#include "graphics/MemoryImage.h"
#include "platform/GamepadActions.h"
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

bool IsRainSeedCoin(const Coin* theCoin)
{
	return theCoin != nullptr && !theCoin->mDead
		&& theCoin->mType == CoinType::COIN_USABLE_SEED_PACKET;
}

bool IsLiveZombiquariumZombie(Zombie* theZombie)
{
	return theZombie != nullptr && !theZombie->mDead && !theZombie->IsDeadOrDying();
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
	ClearBeghouledSelection();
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

bool GamepadBoardCursor::IsBeghouled() const
{
	return mBoard != nullptr && mBoard->mApp != nullptr
		&& (mBoard->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_BEGHOULED
			|| mBoard->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_BEGHOULED_TWIST);
}

bool GamepadBoardCursor::IsBeghouledTwist() const
{
	return mBoard != nullptr && mBoard->mApp != nullptr
		&& mBoard->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_BEGHOULED_TWIST;
}

bool GamepadBoardCursor::IsZombiquarium() const
{
	return mBoard != nullptr && mBoard->mApp != nullptr
		&& mBoard->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_ZOMBIQUARIUM;
}

bool GamepadBoardCursor::IsRainingSeeds() const
{
	return mBoard != nullptr && mBoard->mApp != nullptr
		&& mBoard->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_RAINING_SEEDS;
}

bool GamepadBoardCursor::IsSeedPacketPickupSelection() const
{
	if (mBoard == nullptr || mBoard->mApp == nullptr)
		return false;

	// Raining Seeds drops usable seed packets from the sky; the Slot Machine
	// spits them out as prizes. In both modes they are the only cards the
	// slot cursor may select. Vasebreaker pots can also release usable seed
	// packets: as soon as one has appeared, the slot cursor selects those
	// pickups (falling back to the visible bank card when none are out).
	if (IsRainingSeeds() || mBoard->mApp->IsSlotMachineLevel())
		return true;
	if (mBoard->mApp->IsScaryPotterLevel())
	{
		for (Coin* aCoin : mBoard->mCoins)
		{
			if (IsRainSeedCoin(aCoin))
				return true;
		}
	}
	return false;
}

bool GamepadBoardCursor::CanSelectSeedBankSlot() const
{
	if (mBoard == nullptr || mBoard->mApp == nullptr || mBoard->mSeedBank == nullptr)
		return false;

	// Whack a Zombie and Vasebreaker only slide the seed bank in after the
	// player has collected some sun. Until it has actually appeared, LB/RB
	// must not select the still-hidden cards (Raining Seeds' rule).
	if (mBoard->mApp->IsWhackAZombieLevel() || mBoard->mApp->IsScaryPotterLevel())
		return mBoard->mSeedBank->mY >= 0;
	return true;
}

void GamepadBoardCursor::AutoCollectDrops()
{
	if (mBoard == nullptr)
		return;

	for (Coin* aCoin : mBoard->mCoins)
	{
		if (aCoin == nullptr || aCoin->mDead || aCoin->mIsBeingCollected)
			continue;
		// In It's Raining Seeds and the Slot Machine the usable seed packets
		// are pick-ups the player chooses between, not resources to vacuum
		// up. LB/RB cycles through the packets that have appeared and A picks
		// the selected one.
		if (IsSeedPacketPickupSelection() && aCoin->mType == CoinType::COIN_USABLE_SEED_PACKET)
			continue;
		// Reuse the click path so the collect animation, sun value and score
		// handling stay in the original Coin implementation.
		aCoin->MouseDown(0, 0, 1);
	}
}

Coin* GamepadBoardCursor::GetSelectedRainCoin()
{
	if (mBoard == nullptr || mRainSelectedCoinId == CoinID::COINID_NULL)
		return nullptr;

	Coin* aCoin = mBoard->mCoins.DataArrayTryToGet(static_cast<unsigned int>(mRainSelectedCoinId));
	return IsRainSeedCoin(aCoin) ? aCoin : nullptr;
}

void GamepadBoardCursor::EnsureRainingSeedsSelection()
{
	if (!IsSeedPacketPickupSelection())
	{
		mRainSelectedCoinId = CoinID::COINID_NULL;
		return;
	}

	if (GetSelectedRainCoin() != nullptr)
		return;

	mRainSelectedCoinId = CoinID::COINID_NULL;
	for (Coin* aCoin : mBoard->mCoins)
	{
		if (IsRainSeedCoin(aCoin))
		{
			mRainSelectedCoinId = static_cast<CoinID>(mBoard->mCoins.DataArrayGetID(aCoin));
			return;
		}
	}
}

void GamepadBoardCursor::CycleRainingSeedsSelection(int theDelta)
{
	if (!IsSeedPacketPickupSelection() || mBoard == nullptr)
		return;

	// Put a carried card (whether it came from the bank or from a fallen
	// packet) back before choosing another one, just like MoveSlot does.
	if (mBoard->mCursorObject != nullptr)
	{
		const CursorType aCursorType = mBoard->mCursorObject->mCursorType;
		if (aCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_BANK
			|| aCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_USABLE_COIN)
			mBoard->RefreshSeedPacketFromCursor();
	}

	EnsureRainingSeedsSelection();
	const unsigned int aCurrentId = static_cast<unsigned int>(mRainSelectedCoinId);
	int aCount = 0;
	int aCurrentIndex = -1;
	for (Coin* aCoin : mBoard->mCoins)
	{
		if (!IsRainSeedCoin(aCoin))
			continue;
		if (mBoard->mCoins.DataArrayGetID(aCoin) == aCurrentId)
			aCurrentIndex = aCount;
		++aCount;
	}

	if (aCount == 0)
	{
		mRainSelectedCoinId = CoinID::COINID_NULL;
		return;
	}

	int aNextIndex;
	if (aCurrentIndex < 0)
		aNextIndex = theDelta > 0 ? 0 : aCount - 1;
	else
	{
		aNextIndex = (aCurrentIndex + theDelta) % aCount;
		if (aNextIndex < 0)
			aNextIndex += aCount;
	}

	int aIndex = 0;
	for (Coin* aCoin : mBoard->mCoins)
	{
		if (!IsRainSeedCoin(aCoin))
			continue;
		if (aIndex == aNextIndex)
		{
			mRainSelectedCoinId = static_cast<CoinID>(mBoard->mCoins.DataArrayGetID(aCoin));
			break;
		}
		++aIndex;
	}
}

Zombie* GamepadBoardCursor::GetZombiquariumTarget()
{
	if (!IsZombiquarium() || mBoard == nullptr || mZombiquariumTargetId == ZombieID::ZOMBIEID_NULL)
		return nullptr;

	Zombie* aZombie = mBoard->ZombieTryToGet(mZombiquariumTargetId);
	return IsLiveZombiquariumZombie(aZombie) ? aZombie : nullptr;
}

void GamepadBoardCursor::EnsureZombiquariumTarget()
{
	if (!IsZombiquarium() || mBoard == nullptr)
	{
		mZombiquariumTargetId = ZombieID::ZOMBIEID_NULL;
		return;
	}

	if (GetZombiquariumTarget() != nullptr)
		return;

	mZombiquariumTargetId = ZombieID::ZOMBIEID_NULL;
	int aCellWidth;
	int aCellHeight;
	GetCellSize(aCellWidth, aCellHeight);
	const int aCursorCenterX = mBoard->GridToPixelX(mGridX, mGridY) + 40;
	const int aCursorCenterY = mBoard->GridToPixelY(mGridX, mGridY) + aCellHeight / 2;

	int64_t aBestDistance = -1;
	for (Zombie* aZombie : mBoard->mZombies)
	{
		if (!IsLiveZombiquariumZombie(aZombie))
			continue;
		const int64_t aDeltaX = static_cast<int64_t>(std::lround(aZombie->mPosX + 50.0f)) - aCursorCenterX;
		const int64_t aDeltaY = static_cast<int64_t>(std::lround(aZombie->mPosY + 40.0f)) - aCursorCenterY;
		const int64_t aDistance = aDeltaX * aDeltaX + aDeltaY * aDeltaY;
		if (aBestDistance < 0 || aDistance < aBestDistance)
		{
			aBestDistance = aDistance;
			mZombiquariumTargetId = mBoard->ZombieGetID(aZombie);
		}
	}
}

void GamepadBoardCursor::MoveZombiquariumTarget(int theDirection)
{
	if (!IsZombiquarium() || mBoard == nullptr)
		return;

	Zombie* aCurrent = GetZombiquariumTarget();
	if (aCurrent == nullptr)
	{
		EnsureZombiquariumTarget();
		return;
	}

	int aOldX;
	int aOldY;
	int aOldWidth;
	int aOldHeight;
	GetCursorBounds(aOldX, aOldY, aOldWidth, aOldHeight);

	const double aCurrentX = aCurrent->mPosX + 50.0;
	const double aCurrentY = aCurrent->mPosY + 40.0;
	Zombie* aBest = nullptr;
	double aBestScore = 0.0;
	for (Zombie* aZombie : mBoard->mZombies)
	{
		if (aZombie == aCurrent || !IsLiveZombiquariumZombie(aZombie))
			continue;
		const double aDeltaX = static_cast<double>(aZombie->mPosX) + 50.0 - aCurrentX;
		const double aDeltaY = static_cast<double>(aZombie->mPosY) + 40.0 - aCurrentY;
		double aPrimary = 0.0;
		double aPerpendicular = 0.0;
		switch (theDirection)
		{
			case BOARD_UP: aPrimary = -aDeltaY; aPerpendicular = std::abs(aDeltaX); break;
			case BOARD_RIGHT: aPrimary = aDeltaX; aPerpendicular = std::abs(aDeltaY); break;
			case BOARD_DOWN: aPrimary = aDeltaY; aPerpendicular = std::abs(aDeltaX); break;
			case BOARD_LEFT: aPrimary = -aDeltaX; aPerpendicular = std::abs(aDeltaY); break;
			default: break;
		}
		if (aPrimary <= 0.0 || aPerpendicular > aPrimary * 1.1 + 64.0)
			continue;
		const double aScore = aPrimary + aPerpendicular * (aPerpendicular < 64.0 ? 0.5 : 2.0);
		if (aBest == nullptr || aScore < aBestScore)
		{
			aBest = aZombie;
			aBestScore = aScore;
		}
	}

	if (aBest == nullptr)
		return;

	mZombiquariumTargetId = mBoard->ZombieGetID(aBest);
	int aNewX;
	int aNewY;
	int aNewWidth;
	int aNewHeight;
	GetCursorBounds(aNewX, aNewY, aNewWidth, aNewHeight);
	if (aNewX != aOldX || aNewY != aOldY)
	{
		mGridMoveAnimStart = PlatformGetTicks();
		mGridMoveAnimOffsetX = aOldX - aNewX;
		mGridMoveAnimOffsetY = aOldY - aNewY;
	}
}

void GamepadBoardCursor::FeedZombiquariumTarget()
{
	if (!IsZombiquarium() || mBoard == nullptr || mBoard->mChallenge == nullptr)
		return;

	Zombie* aZombie = GetZombiquariumTarget();
	if (aZombie == nullptr)
		return;
	if (mBoard->mCursorObject != nullptr
		&& mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_NORMAL)
		return;

	// ZombiquariumMouseDown drops a brain at the clicked water position.
	// Aim it at the same anchor ZombiquariumFindClosestBrain measures from so
	// the target zombie notices the brain right away.
	const int aPixelX = std::clamp(static_cast<int>(std::lround(aZombie->mPosX + 50.0f)), 80, 720);
	const int aPixelY = std::clamp(static_cast<int>(std::lround(aZombie->mPosY + 40.0f)), 90, 430);
	mBoard->mChallenge->ZombiquariumMouseDown(aPixelX, aPixelY);
}

void GamepadBoardCursor::ClampCursor()
{
	if (mBoard == nullptr)
		return;

	const int aNumPackets = mBoard->mSeedBank ? mBoard->mSeedBank->mNumPackets : 0;
	if (aNumPackets <= 0)
		mSlotIndex = 0;
	else
	{
		mSlotIndex = std::clamp(mSlotIndex, 0, aNumPackets - 1);
		if (!IsSlotFrameValid(mBoard, mSlotIndex))
		{
			// Conveyor belts (and the Beghouled upgrade row) keep SEED_NONE
			// placeholders after the packets that have actually appeared.
			// Never leave the selection cursor on one of those empty slots.
			for (int aStep = 1; aStep < aNumPackets; ++aStep)
			{
				int aCandidate = (mSlotIndex + aStep) % aNumPackets;
				if (IsSlotFrameValid(mBoard, aCandidate))
				{
					mSlotIndex = aCandidate;
					break;
				}
			}
		}
	}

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
	else if (IsBeghouled())
	{
		// Beghouled only uses the leftmost 8 columns and top 5 rows.
		mGridX = std::clamp(mGridX, 0, BEGHOULED_MAX_GRIDSIZEX - 1);
		mGridY = std::clamp(mGridY, 0, BEGHOULED_MAX_GRIDSIZEY - 1);
	}
	else
	{
		mGridX = std::clamp(mGridX, 0, MAX_GRID_SIZE_X - 1);
		const int aLastRow = mBoard->StageHas6Rows() ? MAX_GRID_SIZE_Y - 1 : MAX_GRID_SIZE_Y - 2;
		mGridY = std::clamp(mGridY, 0, aLastRow);
	}

	if (IsSeedPacketPickupSelection())
		EnsureRainingSeedsSelection();
	if (IsZombiquarium())
		EnsureZombiquariumTarget();
}

void GamepadBoardCursor::GetCellSize(int& theWidth, int& theHeight) const
{
	theWidth = 80;
	theHeight = IsZenGarden() || mBoard->StageHasPool() || mBoard->StageHasRoof() ? 85 : 100;
}

void GamepadBoardCursor::GetCellCenter(int& theX, int& theY)
{
	int aWidth;
	int aHeight;
	int aX;
	int aY;
	GetCursorBounds(aX, aY, aWidth, aHeight);
	theX = aX + aWidth / 2;
	theY = aY + aHeight / 2;
}

void GamepadBoardCursor::GetAnimatedCellCenter(int& theX, int& theY)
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

void GamepadBoardCursor::GetCursorBounds(int& theX, int& theY, int& theWidth, int& theHeight)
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

	if (IsZombiquarium())
	{
		if (Zombie* aZombie = GetZombiquariumTarget())
		{
			// Zombies swim freely and do not belong to lawn cells, so the
			// planting cursor follows the selected zombie itself. The anchor
			// matches the point ZombiquariumFindClosestBrain measures from.
			theX = static_cast<int>(std::lround(aZombie->mPosX + 50.0f)) - 40;
			theY = static_cast<int>(std::lround(aZombie->mPosY + 40.0f)) - 50;
			theWidth = 80;
			theHeight = 100;
			return;
		}
	}

	GetCellSize(theWidth, theHeight);
	theX = mBoard->GridToPixelX(mGridX, mGridY);
	theY = mBoard->GridToPixelY(mGridX, mGridY);
}

int GamepadBoardCursor::ReadNavigationDirection(const GamepadInputState& theState)
{
	const bool aDpadUp = theState.IsDown(GamepadAction::NavigateUp);
	const bool aDpadDown = theState.IsDown(GamepadAction::NavigateDown);
	const bool aDpadLeft = theState.IsDown(GamepadAction::NavigateLeft);
	const bool aDpadRight = theState.IsDown(GamepadAction::NavigateRight);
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

	const float aX = theState.GetAxis(GamepadAxis::LeftX);
	const float aY = theState.GetAxis(GamepadAxis::LeftY);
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

	if (mBoard->mCursorObject != nullptr)
	{
		const CursorType aCursorType = mBoard->mCursorObject->mCursorType;
		if (aCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_BANK
			|| aCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_USABLE_COIN)
		{
			// Changing the selected packet puts a held seed back before moving
			// the slot cursor; otherwise the cursor would point at a different
			// packet than the one being carried.
			mBoard->RefreshSeedPacketFromCursor();
		}
	}

	// Conveyor belts and other dynamic seed banks may have empty placeholder
	// slots after the packets that have appeared. Cycle only through occupied
	// slots, wrapping around to the last/first real card.
	int aNext = mSlotIndex;
	for (int aStep = 0; aStep < aNumPackets; ++aStep)
	{
		aNext = (aNext + theDelta) % aNumPackets;
		if (aNext < 0)
			aNext += aNumPackets;
		if (IsSlotFrameValid(mBoard, aNext))
		{
			mSlotIndex = aNext;
			return;
		}
	}
}

void GamepadBoardCursor::MoveGrid(int theDirection)
{
	if (IsTreeOfWisdom())
		return;

	if (IsZombiquarium())
	{
		MoveZombiquariumTarget(theDirection);
		return;
	}

	const int aOldX = mBoard->GridToPixelX(mGridX, mGridY);
	const int aOldY = mBoard->GridToPixelY(mGridX, mGridY);

	if (IsBeghouled() && !IsBeghouledTwist() && mBeghouledSourceX >= 0)
	{
		// With a plant selected, the lawn cursor directly represents the
		// direction of the move: each direction lands on that neighbouring
		// cell around the selected plant instead of walking away from it.
		int aTargetX = mBeghouledSourceX;
		int aTargetY = mBeghouledSourceY;
		switch (theDirection)
		{
			case BOARD_UP: --aTargetY; break;
			case BOARD_RIGHT: ++aTargetX; break;
			case BOARD_DOWN: ++aTargetY; break;
			case BOARD_LEFT: --aTargetX; break;
			default: break;
		}
		aTargetX = std::clamp(aTargetX, 0, BEGHOULED_MAX_GRIDSIZEX - 1);
		aTargetY = std::clamp(aTargetY, 0, BEGHOULED_MAX_GRIDSIZEY - 1);
		if (aTargetX != mGridX || aTargetY != mGridY)
		{
			mGridX = aTargetX;
			mGridY = aTargetY;
			const int aNewX = mBoard->GridToPixelX(mGridX, mGridY);
			const int aNewY = mBoard->GridToPixelY(mGridX, mGridY);
			mGridMoveAnimStart = PlatformGetTicks();
			mGridMoveAnimOffsetX = aOldX - aNewX;
			mGridMoveAnimOffsetY = aOldY - aNewY;
		}
		return;
	}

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

void GamepadBoardCursor::ActivateSelectedSeedPacket()
{
	if (mBoard == nullptr || mBoard->mSeedBank == nullptr)
		return;
	if (!IsSlotFrameValid(mBoard, mSlotIndex))
		return;

	mBoard->mSeedBank->mSeedPackets[mSlotIndex].MouseDown(0, 0, 1);
}

void GamepadBoardCursor::UseHammerAtCursor()
{
	if (mBoard == nullptr || mBoard->mApp == nullptr || mBoard->mChallenge == nullptr
		|| mBoard->mCursorObject == nullptr)
		return;

	if (mBoard->mApp->IsWhackAZombieLevel())
	{
		// Whack a Zombie keeps the hammer as its normal cursor. X swings it at
		// the board cursor's cell; A remains the seed-slot button.
		if (mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_HAMMER)
			return;
		int aPixelX;
		int aPixelY;
		GetCellCenter(aPixelX, aPixelY);
		mBoard->mChallenge->MouseDownWhackAZombie(aPixelX, aPixelY);
		mPlantAnimStart = PlatformGetTicks();
		return;
	}

	if (mBoard->mApp->IsScaryPotterLevel())
	{
		// Vasebreaker: X smashes the vase under the board cursor. The mouse
		// only treats a pot as clickable in this state, so match that guard.
		if (mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_NORMAL
			|| mBoard->mChallenge->mChallengeState != ChallengeState::STATECHALLENGE_NORMAL)
			return;
		GridItem* aPot = mBoard->GetGridItemAt(GridItemType::GRIDITEM_SCARY_POT, mGridX, mGridY);
		if (aPot == nullptr)
			return;
		mBoard->mChallenge->ScaryPotterMalletPot(aPot);
		mPlantAnimStart = PlatformGetTicks();
		return;
	}
}

void GamepadBoardCursor::ClearBeghouledSelection()
{
	mBeghouledSourceX = -1;
	mBeghouledSourceY = -1;
}

void GamepadBoardCursor::HandleBeghouledAction()
{
	if (mBoard == nullptr || mBoard->mChallenge == nullptr)
		return;

	Challenge* aChallenge = mBoard->mChallenge.get();
	if (aChallenge->mChallengeState != ChallengeState::STATECHALLENGE_NORMAL)
		return;

	if (IsBeghouledTwist())
	{
		// Rotate the block shown by the sticky twist anchor. Along the last
		// column/row the board cursor is off the valid anchor range; the
		// overlay stays on its previous anchor and B rotates that block.
		const int aAnchorX = aChallenge->mGamepadTwistAnchorX;
		const int aAnchorY = aChallenge->mGamepadTwistAnchorY;
		if (aAnchorX < 0 || aAnchorY < 0)
		{
			int aPixelX;
			int aPixelY;
			GetCellCenter(aPixelX, aPixelY);
			aChallenge->BeghouledTwistMouseDown(aPixelX, aPixelY);
			return;
		}
		// BeghouledTwistMouseDown treats the clicked point as part of the
		// top-left cell of a 2x2 block; use the centre of that anchor cell.
		const int aPixelX = mBoard->GridToPixelX(aAnchorX, aAnchorY) + 40;
		const int aPixelY = mBoard->GridToPixelY(aAnchorX, aAnchorY) + 50;
		aChallenge->BeghouledTwistMouseDown(aPixelX, aPixelY);
		return;
	}

	Plant* aPlant = mBoard->GetTopPlantAt(mGridX, mGridY, PlantPriority::TOPPLANT_ANY);
	if (mBeghouledSourceX < 0)
	{
		if (aPlant != nullptr && !aPlant->mDead)
		{
			mBeghouledSourceX = mGridX;
			mBeghouledSourceY = mGridY;
			return;
		}
		return;
	}

	if (mGridX == mBeghouledSourceX && mGridY == mBeghouledSourceY)
	{
		// A on the selected plant again clears the selection.
		ClearBeghouledSelection();
		return;
	}

	const int aDeltaX = mGridX - mBeghouledSourceX;
	const int aDeltaY = mGridY - mBeghouledSourceY;
	if (std::abs(aDeltaX) + std::abs(aDeltaY) != 1)
	{
		// A on a non-adjacent plant moves the selection there instead of
		// rejecting the press.
		if (aPlant != nullptr && !aPlant->mDead)
		{
			mBeghouledSourceX = mGridX;
			mBeghouledSourceY = mGridY;
		}
		return;
	}

	// Reuse the mouse drag path so validation, the swap, falling and the
	// invalid-move nudge stay identical to mouse play. The drag distance is
	// one full cell in the direction of the second cursor position.
	const int aStartX = mBoard->GridToPixelX(mBeghouledSourceX, mBeghouledSourceY) + 40;
	const int aStartY = mBoard->GridToPixelY(mBeghouledSourceX, mBeghouledSourceY) + 50;
	aChallenge->BeghouledDragStart(aStartX, aStartY);
	aChallenge->BeghouledDragUpdate(aStartX + aDeltaX * 80, aStartY + aDeltaY * 100);
	aChallenge->BeghouledDragCancel();
	if (aChallenge->mChallengeState != ChallengeState::STATECHALLENGE_NORMAL)
		ClearBeghouledSelection();
}

void GamepadBoardCursor::PickAndPlant()
{
	if (mBoard == nullptr || mBoard->mCursorObject == nullptr)
		return;

	if (IsZombiquarium() || IsBeghouled())
	{
		// A stays the seed-slot action in these modes. The board-specific
		// action is on B: swapping/rotating in Beghouled, feeding in
		// Zombiquarium.
		ActivateSelectedSeedPacket();
		return;
	}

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
		const CursorType aCursorType = mBoard->mCursorObject->mCursorType;
		// Whack a Zombie's resting cursor is the hammer, but A is still the
		// seed-slot action there (X swings the hammer). In every other mode a
		// non-normal cursor is not allowed to pick a bank packet.
		const bool aWhackHammer = aCursorType == CursorType::CURSOR_TYPE_HAMMER
			&& mBoard->mApp->IsWhackAZombieLevel();
		if (aCursorType != CursorType::CURSOR_TYPE_NORMAL && !aWhackHammer)
			return;

		if (aCursorType == CursorType::CURSOR_TYPE_NORMAL)
		{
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
		}

		if (IsSeedPacketPickupSelection())
		{
			// Raining Seeds has no seed bank, and Slot Machine reels are not
			// selectable cards. In both modes the slots are the usable
			// seed-packet pickups; pick the one LB/RB focused.
			Coin* aCoin = GetSelectedRainCoin();
			if (aCoin == nullptr)
				return;
			aCoin->MouseDown(0, 0, 1);
		}
		else
		{
			if (!CanSelectSeedBankSlot() || mBoard->mSeedBank == nullptr
				|| mSlotIndex < 0 || mSlotIndex >= mBoard->mSeedBank->mNumPackets)
				return;

			SeedPacket& aPacket = mBoard->mSeedBank->mSeedPackets[mSlotIndex];
			if (aPacket.mPacketType == SeedType::SEED_NONE)
				return;

			// This is the same pickup path as clicking the packet: it handles
			// cooldowns, sun cost, quest requirements, tutorial state and sounds.
			aPacket.MouseDown(0, 0, 1);
		}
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

void GamepadBoardCursor::TryWakeStinky()
{
	if (!IsZenGarden() || mBoard->mApp == nullptr || mBoard->mApp->mZenGarden == nullptr)
		return;

	// A normal mouse click only wakes Stinky when he is actually asleep; use
	// the same condition and the original WakeStinky state change.
	ZenGarden* aZenGarden = mBoard->mApp->mZenGarden.get();
	if (aZenGarden->GetStinky() != nullptr && aZenGarden->IsStinkySleeping())
		aZenGarden->WakeStinky();
}

void GamepadBoardCursor::TryFeedStinkyChocolate()
{
	if (!IsZenGarden() || mBoard->mApp == nullptr || mBoard->mApp->mZenGarden == nullptr)
		return;

	// FeedChocolateToStinky performs the same checks and effects as using
	// the chocolate tool on a highlighted Stinky with the mouse.
	mBoard->mApp->mZenGarden->FeedChocolateToStinky();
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
	const bool aHammerCursor = aCursorType == CursorType::CURSOR_TYPE_HAMMER;
	if (mBoard->IsPlantInCursor() || aGardenToolCursor || aCobCannonTarget || aHammerCursor)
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

	if (IsBeghouled())
	{
		// mHighlighted is the same additive flash the game normally applies
		// from mouse hover. Keep the first-half selection visible while the
		// board cursor moves to the adjacent target cell.
		for (Plant* aPlant : mBoard->mPlants)
		{
			if (aPlant != nullptr && !aPlant->mDead)
				aPlant->mHighlighted = false;
		}
		if (!IsBeghouledTwist() && mBeghouledSourceX >= 0)
		{
			Plant* aSelectedPlant = mBoard->GetTopPlantAt(
				mBeghouledSourceX, mBeghouledSourceY, PlantPriority::TOPPLANT_ANY);
			if (aSelectedPlant != nullptr)
				aSelectedPlant->mHighlighted = true;
		}
	}

	if (mUsingGamepad && mBoard->mApp->IsScaryPotterLevel())
	{
		// Board::UpdateMousePosition normally marks the vase under the mouse
		// pointer. While the gamepad owns the cursor, replace that stale hover
		// highlight with the vase under the gamepad grid cursor.
		GridItem* aFocusedPot = mBoard->GetGridItemAt(
			GridItemType::GRIDITEM_SCARY_POT, mGridX, mGridY);
		for (GridItem* aGridItem : mBoard->mGridItems)
		{
			if (aGridItem != nullptr && !aGridItem->mDead
				&& aGridItem->mGridItemType == GridItemType::GRIDITEM_SCARY_POT)
				aGridItem->mHighlighted = aGridItem == aFocusedPot;
		}
	}
}

void GamepadBoardCursor::Update(const GamepadInputState* theState)
{
	if (mBoard == nullptr || mBoard->mApp == nullptr)
		return;

	if (theState == nullptr)
	{
		mActive = false;
		mSuppressUntilNeutral = false;
		mLeftBumperHeld = false;
		mRightBumperHeld = false;
		mLeftTriggerHeld = false;
		mRightTriggerHeld = false;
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
		mLeftTriggerHeld = false;
		mRightTriggerHeld = false;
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

	if (IsSeedPacketPickupSelection() && mBoard->mCursorObject != nullptr
		&& mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_USABLE_COIN)
	{
		// Follow a card picked through the mouse as well.
		Coin* aHeldCoin = mBoard->mCoins.DataArrayTryToGet(
			static_cast<unsigned int>(mBoard->mCursorObject->mCoinID));
		if (IsRainSeedCoin(aHeldCoin))
			mRainSelectedCoinId = mBoard->mCursorObject->mCoinID;
	}

	if (IsBeghouled())
	{
		if (IsBeghouledTwist())
			ClearBeghouledSelection();
		else if (mBeghouledSourceX >= 0)
		{
			Plant* aSelectedPlant = mBoard->GetTopPlantAt(
				mBeghouledSourceX, mBeghouledSourceY, PlantPriority::TOPPLANT_ANY);
			if (aSelectedPlant == nullptr || aSelectedPlant->mDead
				|| mBoard->mChallenge == nullptr
				|| mBoard->mChallenge->mChallengeState != ChallengeState::STATECHALLENGE_NORMAL)
				ClearBeghouledSelection();
		}
	}

	const bool aSouth = theState->IsDown(GamepadAction::Confirm);
	const bool aEast = theState->IsDown(GamepadAction::Cancel);
	const bool aLeftTrigger = theState->IsDown(GamepadAction::LeftTrigger);
	const bool aRightTrigger = theState->IsDown(GamepadAction::RightTrigger);
	const bool aLeftBumper = theState->IsDown(GamepadAction::LeftShoulder)
		|| aLeftTrigger;
	const bool aRightBumper = theState->IsDown(GamepadAction::RightShoulder)
		|| aRightTrigger;
	const bool aStart = theState->IsDown(GamepadAction::MenuStart);
	const bool aBack = theState->IsDown(GamepadAction::MenuBack);
	const bool aWest = theState->IsDown(GamepadAction::ContextWest);
	const bool aNorth = theState->IsDown(GamepadAction::ContextNorth);
	const float aX = theState->GetAxis(GamepadAxis::LeftX);
	const float aY = theState->GetAxis(GamepadAxis::LeftY);
	const bool aDpadUp = theState->IsDown(GamepadAction::NavigateUp);
	const bool aDpadDown = theState->IsDown(GamepadAction::NavigateDown);
	const bool aDpadLeft = theState->IsDown(GamepadAction::NavigateLeft);
	const bool aDpadRight = theState->IsDown(GamepadAction::NavigateRight);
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

	if (mBoard->mApp->mCrazyDaveState != CrazyDaveState::CRAZY_DAVE_OFF)
	{
		// While Crazy Dave is on screen in a playing scene (Vasebreaker's
		// inter-stage talks and the Zen Garden tutorial), the board cursor
		// must not plant or dig. A advances the speech just like a mouse
		// click, using the scene's own dialogue handler.
		if (mBoard->mApp->mCrazyDaveMessageIndex != -1)
		{
			if (aSouth)
			{
				if (!mConfirmHeld)
				{
					mConfirmHeld = true;
					if (mBoard->mApp->IsScaryPotterLevel())
					{
						if (mBoard->mChallenge != nullptr)
							mBoard->mChallenge->AdvanceCrazyDaveDialog();
					}
			else if (IsZenGarden() && mBoard->mApp->mZenGarden != nullptr)
			{
				mBoard->mApp->mZenGarden->AdvanceCrazyDaveDialog();
			}
				}
			}
			else
			{
				mConfirmHeld = false;
			}
		}
		else
		{
			mConfirmHeld = false;
		}
		if (aGamepadIntent)
			mUsingGamepad = true;
		return;
	}

	int aTriggerDelta = 0;
	const bool aLeftTriggerPressed = aLeftTrigger && !mLeftTriggerHeld;
	const bool aRightTriggerPressed = aRightTrigger && !mRightTriggerHeld;
	if (aLeftTrigger != mLeftTriggerHeld)
	{
		mLeftTriggerHeld = aLeftTrigger;
		if (aLeftTrigger)
			++aTriggerDelta;
	}
	if (aRightTrigger != mRightTriggerHeld)
	{
		mRightTriggerHeld = aRightTrigger;
		if (aRightTrigger)
			--aTriggerDelta;
	}

	if (aGamepadIntent)
		mUsingGamepad = true;
	if (mUsingGamepad)
		AutoCollectDrops();

	if (IsZenGarden() && (aLeftTriggerPressed || aRightTriggerPressed))
	{
		// In the Zen Garden the triggers are dedicated Stinky shortcuts:
		// LT wakes the sleeping snail, RT feeds him chocolate. They no longer
		// share the LB/RB garden-tool cycling on this screen.
		mLeftBumperHeld = aLeftBumper;
		mRightBumperHeld = aRightBumper;
		if (aLeftTriggerPressed)
			TryWakeStinky();
		if (aRightTriggerPressed)
			TryFeedStinkyChocolate();
		RefreshCursorVisuals();
		return;
	}

	if (mBoard->mApp->IsSlotMachineLevel() && aTriggerDelta != 0)
	{
		// Only the LT/RT triggers pull the Slot Machine lever. LB/RB remain
		// ordinary seed-slot buttons and never trigger the lever.
		mLeftBumperHeld = aLeftBumper;
		mRightBumperHeld = aRightBumper;
		if (mBoard->mChallenge != nullptr)
			mBoard->mChallenge->SlotMachineTryPullLever();
		RefreshCursorVisuals();
		return;
	}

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

	if (aWestPressed
		&& (IsBeghouled() || IsZombiquarium()
			|| mBoard->mApp->IsWhackAZombieLevel() || mBoard->mApp->IsScaryPotterLevel()))
	{
		// X is free in these in-level mini-games (there is no shop to open
		// here), so the former East/B board actions move to X:
		// Beghouled swap / twist, Zombiquarium feeding, and the hammer in
		// Whack a Zombie / Vasebreaker.
		if (IsBeghouled())
			HandleBeghouledAction();
		else if (IsZombiquarium())
			FeedZombiquariumTarget();
		else
			UseHammerAtCursor();
		RefreshCursorVisuals();
		return;
	}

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
		if (IsSeedPacketPickupSelection())
		{
			CycleRainingSeedsSelection(aSlotDelta);
			RefreshCursorVisuals();
			return;
		}
		if (!CanSelectSeedBankSlot())
		{
			// In Whack a Zombie / Vasebreaker the seed bank only slides in
			// after some sun has been collected; don't select hidden cards.
			RefreshCursorVisuals();
			return;
		}
		if (mBoard->mCursorObject != nullptr
			&& mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_COBCANNON_TARGET)
		{
			// Moving the seed-slot cursor means the player is returning to
			// seed selection. Cancel the Cob Cannon aim before changing slots so
			// the following A press picks/plants a seed instead of firing the
			// still-active cannon target.
			mBoard->RefreshSeedPacketFromCursor();
		}
		MoveSlot(aSlotDelta);
		if (IsBeghouled())
			ClearBeghouledSelection();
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
		&& (mBoard->IsPlantInCursor()
			|| mBoard->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_COBCANNON_TARGET))
	{
		// Mirror the mouse cancel path: return a selected seed to its bank or
		// seed coin, and cancel a Cob Cannon aim. RefreshSeedPacketFromCursor
		// also clears the remaining non-bank plant cursor states.
		if (!mShovelHeld)
		{
			mShovelHeld = true;
			mShovelDigTriggered = true;
			mBoard->RefreshSeedPacketFromCursor();
			RefreshCursorVisuals();
		}
		return;
	}

	if (aEast && (IsZenGarden() || IsTreeOfWisdom()))
	{
		if (!mShovelHeld)
		{
			mShovelHeld = true;
			mShovelDigTriggered = true;
			if (mBoard->mCursorObject != nullptr
				&& mBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_NORMAL)
			{
				mBoard->ClearCursor();
				RefreshCursorVisuals();
			}
			else
				OpenBoardMenu();
		}
		return;
	}

	if (aEast)
	{
		// The hold-to-dig shortcut exists only where the level actually
		// exposes a usable shovel. Modes without one (Whack a Zombie, Wallnut
		// Bowling, Beghouled, ...) simply keep updating the gamepad cursor
		// after the selection-cancel branches above instead of entering a
		// shovel-hold state that would freeze cursor visuals.
		if (!mBoard->mShowShovel || !mBoard->CanInteractWithBoardButtons())
		{
			RefreshCursorVisuals();
			return;
		}
		if (!mShovelHeld)
		{
			mShovelHeld = true;
			mShovelDigTriggered = false;
			mShovelHoldStart = PlatformGetTicks();
			RefreshCursorVisuals();
			return;
		}
		if (!mShovelDigTriggered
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
			if (mBoard->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_LAST_STAND)
			{
				// In Last Stand, Start presses the big Start/Continue
				// Onslaught button. It is a non-Widget GameButton, so mirror
				// the mouse MouseUp path.
				GameButton* aButton = mBoard->mStoreButton.get();
				if (mBoard->CanInteractWithBoardButtons() && aButton != nullptr
					&& !aButton->mBtnNoDraw && !aButton->mDisabled)
				{
					mBoard->mChallenge->mChallengeState = ChallengeState::STATECHALLENGE_LAST_STAND_ONSLAUGHT;
					aButton->mBtnNoDraw = true;
					aButton->mDisabled = true;
					mBoard->mZombieCountDown = 10;
					mBoard->mZombieCountDownStart = 10;
					RefreshCursorVisuals();
				}
			}
			// Start never opens the board menu; menu access is on Back/the
			// on-screen menu button. Outside Last Stand this press has no
			// board action.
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

	if (mSlotFrameImage != nullptr && IsSeedPacketPickupSelection())
	{
		if (Coin* aCoin = GetSelectedRainCoin())
		{
			// Raining Seeds has no bank, so reuse the seed-slot selection
			// frame around the fallen seed packet chosen with LB/RB.
			const int aX = static_cast<int>(std::lround(aCoin->mPosX)) - 3;
			const int aY = static_cast<int>(std::lround(aCoin->mPosY)) - 3;
			theGraphics.DrawImage(mSlotFrameImage.get(), aX, aY);
			if (mLetterPImage != nullptr && mDigit1Image != nullptr && mArrowImage != nullptr)
			{
				theGraphics.DrawImage(mLetterPImage.get(), aX + 17, aY - 7);
				theGraphics.DrawImage(mDigit1Image.get(), aX + 27, aY - 7);
				theGraphics.DrawImage(mArrowImage.get(), aX + 18, aY + 12);
			}
		}
	}
	else if (mSlotFrameImage != nullptr && mBoard->mSeedBank != nullptr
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
