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

#include <cstdint>
#include <time.h>
#include "../Coin.h"
#include "../Board.h"
#include "../Plant.h"
#include "../LawnCommon.h"
#include "LawnDialog.h"
#include "GameButton.h"
#include "StoreScreen.h"
#include "../ZenGarden.h"
#include "../SeedPacket.h"
#include "../../LawnApp.h"
#include "../../Resources.h"
#include "../System/Music.h"
#include "SeedChooserScreen.h"
#include "../../GameConstants.h"
#include "../../PvzpLib/PvzpFoley.h"
#include "../../PvzpLib/PvzpCommon.h"
#include "../../PvzpLib/Reanimator.h"
#include "../../PvzpLib/PvzpStringFile.h"
#include "graphics/ImageFont.h"
#include "graphics/MemoryImage.h"
#include "widget/WidgetManager.h"
#include "AchievementsScreen.h"
#include "platform/GamepadManager.h"
#include "platform/Gamepad.h"
#include "platform/GamepadFocusFrame.inl"
#include "platform/Platform.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

constexpr const int STORESCREEN_ITEMOFFSET_1_X = 422;
constexpr const int STORESCREEN_ITEMOFFSET_1_Y = 206;
constexpr const int STORESCREEN_ITEMOFFSET_2_X = 372;
constexpr const int STORESCREEN_ITEMOFFSET_2_Y = 310;
constexpr const int STORESCREEN_ITEMSIZE = 74;
constexpr const int STORESCREEN_COINBANK_X = 650;
constexpr const int STORESCREEN_COINBANK_Y = 559;
constexpr const int STORESCREEN_PAGESTRING_X = 470;
constexpr const int STORESCREEN_PAGESTRING_Y = 500;

static StoreItem gStoreItemSpots[NUM_STORE_PAGES][MAX_PAGE_SPOTS] =
{
	{ STORE_ITEM_PACKET_UPGRADE,    STORE_ITEM_POOL_CLEANER,        STORE_ITEM_RAKE,                STORE_ITEM_ROOF_CLEANER,
	  STORE_ITEM_PLANT_GATLINGPEA,  STORE_ITEM_PLANT_TWINSUNFLOWER, STORE_ITEM_PLANT_GLOOMSHROOM,   STORE_ITEM_PLANT_CATTAIL },
	{ STORE_ITEM_PLANT_SPIKEROCK,   STORE_ITEM_PLANT_GOLD_MAGNET,   STORE_ITEM_PLANT_WINTERMELON,   STORE_ITEM_PLANT_COBCANNON,
	  STORE_ITEM_PLANT_IMITATER,    STORE_ITEM_FIRSTAID,            STORE_ITEM_INVALID,             STORE_ITEM_INVALID },
	{ STORE_ITEM_POTTED_MARIGOLD_1, STORE_ITEM_POTTED_MARIGOLD_2,   STORE_ITEM_POTTED_MARIGOLD_3,   STORE_ITEM_GOLD_WATERINGCAN,
	  STORE_ITEM_FERTILIZER,        STORE_ITEM_BUG_SPRAY,           STORE_ITEM_PHONOGRAPH,          STORE_ITEM_GARDENING_GLOVE },
	{ STORE_ITEM_MUSHROOM_GARDEN,   STORE_ITEM_AQUARIUM_GARDEN,     STORE_ITEM_WHEEL_BARROW,        STORE_ITEM_STINKY_THE_SNAIL,
	  STORE_ITEM_TREE_OF_WISDOM,    STORE_ITEM_TREE_FOOD,           STORE_ITEM_INVALID,             STORE_ITEM_INVALID }
};

StoreScreenOverlay::StoreScreenOverlay(StoreScreen* theParent)
{
	mParent = theParent;
	mMouseVisible = false;
	mHasAlpha = true;
}

void StoreScreenOverlay::Draw(Graphics* g)
{
	mParent->DrawOverlay(g);
}

StoreScreen::StoreScreen(LawnApp* theApp) : Dialog(nullptr, nullptr, DIALOG_STORE, true, theApp->GetString("STORE", "Store"), "", "", BUTTONS_NONE)
{
	mApp = theApp;
	mClip = false;
	mStoreTime = 0;
	mBubbleCountDown = 0;
	mBubbleClickToContinue = false;
	mAmbientSpeechCountDown = 200;
	mPreviousAmbientSpeechIndex = -1;
	mPage = STORE_PAGE_SLOT_UPGRADES;
	mMouseOverItem = STORE_ITEM_INVALID;
	mHatchTimer = 0;
	mShakeX = 0;
	mShakeY = 0;
	mStartDialog = -1;
	mHatchOpen = true;
	mEasyBuyingCheat = false;
	mWaitForDialog = false;
	mCoins.DataArrayInitialize(1024U, "coins");
	mResourceGroups.Acquire("DelayLoad_Store");
	Resize(0, 0, BOARD_WIDTH, BOARD_HEIGHT);
	mPottedPlantSpecs.InitializePottedPlant(SEED_MARIGOLD);
	mPottedPlantSpecs.mDrawVariation = (DrawVariation)RandRangeInt(VARIATION_MARIGOLD_WHITE, VARIATION_MARIGOLD_LIGHT_GREEN);

	mBackButton = std::make_unique<NewLawnButton>(nullptr, StoreScreen::StoreScreen_Back, this);
	mBackButton->mDoFinger = true;
	mBackButton->SetLabel("[STORE_MAIN_MENU_BUTTON]");
	Image* aMenuImage = Sexy::IMAGE_STORE_MAINMENUBUTTON;
	mBackButton->mButtonImage = aMenuImage;
	mBackButton->mOverImage = Sexy::IMAGE_STORE_MAINMENUBUTTONHIGHLIGHT;
	mBackButton->mDownImage = Sexy::IMAGE_STORE_MAINMENUBUTTONDOWN;
	mBackButton->SetFont(Sexy::FONT_HOUSEOFTERROR20);
	mBackButton->SetLabelColor(Color(98, 153, 235));
	mBackButton->SetLabelHiliteColor(Color(167, 192, 235));
	mBackButton->Resize(366, 512, aMenuImage->mWidth, aMenuImage->mHeight);
	mBackButton->mTextOffsetX = -7;
	mBackButton->mTextOffsetY = 1;
	mBackButton->mTextDownOffsetX = 2;
	mBackButton->mTextDownOffsetY = 1;

	mPrevButton = std::make_unique<NewLawnButton>(nullptr, StoreScreen::StoreScreen_Prev, this);
	mPrevButton->mDoFinger = true;
	mPrevButton->SetLabel("");
	Image* aPrevImage = Sexy::IMAGE_STORE_PREVBUTTON;
	mPrevButton->mButtonImage = aPrevImage;
	mPrevButton->mOverImage = Sexy::IMAGE_STORE_PREVBUTTONHIGHLIGHT;
	mPrevButton->mDownImage = Sexy::IMAGE_STORE_PREVBUTTONHIGHLIGHT;
	mPrevButton->SetLabelColor(Color(255, 240, 0));
	mPrevButton->SetLabelHiliteColor(Color(200, 200, 255));
	mPrevButton->Resize(252, 402, aPrevImage->mWidth, aPrevImage->mHeight);

	mNextButton = std::make_unique<NewLawnButton>(nullptr, StoreScreen::StoreScreen_Next, this);
	mNextButton->mDoFinger = true;
	mNextButton->SetLabel("");
	Image* aNextImage = Sexy::IMAGE_STORE_NEXTBUTTON;
	mNextButton->mButtonImage = aNextImage;
	mNextButton->mOverImage = Sexy::IMAGE_STORE_NEXTBUTTONHIGHLIGHT;
	mNextButton->mDownImage = Sexy::IMAGE_STORE_NEXTBUTTONHIGHLIGHT;
	mNextButton->SetLabelColor(Color(255, 240, 0));
	mNextButton->SetLabelHiliteColor(Color(200, 200, 255));
	mNextButton->Resize(596, 402, aNextImage->mWidth, aNextImage->mHeight);

	mOverlayWidget = std::make_unique<StoreScreenOverlay>(this);
	mOverlayWidget->Resize(0, 0, BOARD_WIDTH, BOARD_HEIGHT);

	if (!IsPageShown(STORE_PAGE_PLANT_UPGRADES))
	{
		mPrevButton->mDisabledImage = Sexy::IMAGE_STORE_PREVBUTTONDISABLED;
		mPrevButton->SetDisabled(true);
		mNextButton->mDisabledImage = Sexy::IMAGE_STORE_NEXTBUTTONDISABLED;
		mNextButton->SetDisabled(true);
	}
	mDrawnOnce = false;
	mAddedAtUpdateCount = mApp->mUpdateCount;
	mGoToTreeNow = false;
	mPurchasedFullVersion = false;
	mTrialLockedWhenStoreOpened = mApp->IsTrialStageLocked();
	mGamepadSpot = 0;
	mGamepadFocusKind = 0;
	mGamepadActive = false;
	mGamepadFocusActive = false;
	mGamepadSuppressUntilNeutral = false;
	mGamepadDirection = -1;
	mGamepadStickDirection = -1;
	mGamepadNextRepeatTick = 0;
	mGamepadSouthHeld = false;
	mGamepadEastHeld = false;
	mGamepadPrevHeld = false;
	mGamepadNextHeld = false;
	mGamepadHasMouseSample = false;
	mGamepadLastMouseX = 0;
	mGamepadLastMouseY = 0;
}

StoreScreen::~StoreScreen() = default;

StoreItem StoreScreen::GetStoreItemType(int theSpotIndex)
{
	if (mPage < NUM_STORE_PAGES && theSpotIndex < MAX_PAGE_SPOTS)
	{
		if (mPage == STORE_PAGE_SLOT_UPGRADES && theSpotIndex == 6 && mApp->IsTrialStageLocked())
		{
			return STORE_ITEM_PVZ;
		}
		return gStoreItemSpots[mPage][theSpotIndex];
	}

	PVZP_ASSERT(false);
	return STORE_ITEM_INVALID;
}

bool StoreScreen::IsFullVersionOnly(StoreItem theStoreItem)
{
	if (!mApp->IsTrialStageLocked())
		return false;

	if (theStoreItem == STORE_ITEM_PACKET_UPGRADE && mApp->mPlayerInfo->mPurchases[STORE_ITEM_PACKET_UPGRADE] >= 2)
		return true;

	return theStoreItem == STORE_ITEM_PLANT_TWINSUNFLOWER;
}

bool StoreScreen::IsPottedPlant(StoreItem theStoreItem)
{
	return theStoreItem == STORE_ITEM_POTTED_MARIGOLD_1 || theStoreItem == STORE_ITEM_POTTED_MARIGOLD_2 || theStoreItem == STORE_ITEM_POTTED_MARIGOLD_3;
}

bool StoreScreen::IsComingSoon(StoreItem theStoreItem)
{
	if (IsFullVersionOnly(theStoreItem))
		return true;
	else if (theStoreItem == STORE_ITEM_WHEEL_BARROW)
		return !mApp->mPlayerInfo->mPurchases[STORE_ITEM_MUSHROOM_GARDEN] && !mApp->mPlayerInfo->mPurchases[STORE_ITEM_AQUARIUM_GARDEN];
	else if (IsPottedPlant(theStoreItem))
		return !mApp->HasFinishedAdventure();
	else if (theStoreItem == STORE_ITEM_TREE_FOOD)
		return !mApp->mPlayerInfo->mPurchases[STORE_ITEM_TREE_OF_WISDOM] || mApp->mPlayerInfo->mPurchases[STORE_ITEM_TREE_FOOD] < PURCHASE_COUNT_OFFSET;
	return false;
}

bool StoreScreen::IsItemSoldOut(StoreItem theStoreItem)
{
	PlayerInfo* aPlayer = mApp->mPlayerInfo;
	if (theStoreItem == STORE_ITEM_INVALID)
		return false;
	else if (theStoreItem == STORE_ITEM_PACKET_UPGRADE)
		return aPlayer->mPurchases[STORE_ITEM_PACKET_UPGRADE] >= 4;
	else if (theStoreItem == STORE_ITEM_FERTILIZER || theStoreItem == STORE_ITEM_BUG_SPRAY)
		return aPlayer->mPurchases[theStoreItem] > PURCHASE_COUNT_OFFSET + 15;
	else if (theStoreItem == STORE_ITEM_TREE_FOOD)
		return aPlayer->mPurchases[STORE_ITEM_TREE_FOOD] >= PURCHASE_COUNT_OFFSET + 10;
	else if (theStoreItem == STORE_ITEM_BONUS_LAWN_MOWER)
		return aPlayer->mPurchases[STORE_ITEM_BONUS_LAWN_MOWER] >= 2;
	else if (IsPottedPlant(theStoreItem))
		return mApp->mZenGarden->IsZenGardenFull(true) || aPlayer->mPurchases[theStoreItem] == static_cast<uint32_t>(GetCurrentDaysSince2000(mApp->GetNowTime()));
	else return aPlayer->mPurchases[theStoreItem];
}

bool StoreScreen::IsItemUnavailable(StoreItem theStoreItem)
{
	if (mEasyBuyingCheat)
		return false;

	/*
    if (mApp->HasFinishedAdventure())
        return true;

    bool aTrialStageLocked = mApp->IsTrialStageLocked();
    int aCurrentLevel = mApp->mPlayerInfo->mLevel;
    if (theStoreItem == STORE_ITEM_ROOF_CLEANER)
    {
        return aTrialStageLocked || aCurrentLevel < 42;
    }
    else if (theStoreItem == STORE_ITEM_PLANT_GLOOMSHROOM || theStoreItem == STORE_ITEM_PLANT_CATTAIL)
    {
        return aTrialStageLocked || aCurrentLevel < 35;
    }
    else if (theStoreItem == STORE_ITEM_PLANT_SPIKEROCK || theStoreItem == STORE_ITEM_PLANT_GOLD_MAGNET)
    {
        return aCurrentLevel < 41;
    }

    return
        theStoreItem != STORE_ITEM_PLANT_WINTERMELON &&
        theStoreItem != STORE_ITEM_PLANT_COBCANNON &&
        theStoreItem != STORE_ITEM_PLANT_IMITATER &&
        theStoreItem != STORE_ITEM_FIRSTAID;
    */

	if (theStoreItem == STORE_ITEM_ROOF_CLEANER)
	{
		return mApp->IsTrialStageLocked() || (!mApp->HasFinishedAdventure() && mApp->mPlayerInfo->GetLevel() < 42);
	}
	if (theStoreItem == STORE_ITEM_PLANT_GLOOMSHROOM)
	{
		return mApp->IsTrialStageLocked() || (!mApp->HasFinishedAdventure() && mApp->mPlayerInfo->GetLevel() < 35);
	}
	if (theStoreItem == STORE_ITEM_PLANT_CATTAIL)
	{
		return mApp->IsTrialStageLocked() || (!mApp->HasFinishedAdventure() && mApp->mPlayerInfo->GetLevel() < 35);
	}
	if (theStoreItem == STORE_ITEM_PLANT_SPIKEROCK)
	{
		return !mApp->HasFinishedAdventure() && mApp->mPlayerInfo->GetLevel() < 41;
	}
	if (theStoreItem == STORE_ITEM_PLANT_GOLD_MAGNET)
	{
		return !mApp->HasFinishedAdventure() && mApp->mPlayerInfo->GetLevel() < 41;
	}
	if (theStoreItem == STORE_ITEM_PLANT_WINTERMELON || theStoreItem == STORE_ITEM_PLANT_COBCANNON ||
		theStoreItem == STORE_ITEM_PLANT_IMITATER || theStoreItem == STORE_ITEM_FIRSTAID)
	{
		return !mApp->HasFinishedAdventure();
	}
	return false;
}

void StoreScreen::GetStorePosition(int theSpotIndex, int& thePosX, int& thePosY)
{
	if (theSpotIndex <= 3)
	{
		thePosX = STORESCREEN_ITEMOFFSET_1_X + STORESCREEN_ITEMSIZE * theSpotIndex;
		thePosY = STORESCREEN_ITEMOFFSET_1_Y;
	}
	else
	{
		thePosX = STORESCREEN_ITEMOFFSET_2_X + STORESCREEN_ITEMSIZE * (theSpotIndex - 4);
		thePosY = STORESCREEN_ITEMOFFSET_2_Y;
	}
}

void StoreScreen::DrawItemIcon(Graphics* g, int theItemPosition, StoreItem theItemType, bool theIsForHighlight)
{
	if (theIsForHighlight)
	{
		g->SetDrawMode(Graphics::DRAWMODE_ADDITIVE);
		g->SetColor(Color(255, 255, 255, 96));
		g->SetColorizeImages(true);
	}

	int aPosX, aPosY;
	GetStorePosition(theItemPosition, aPosX, aPosY);
	if (theItemType == STORE_ITEM_PACKET_UPGRADE)
	{
		g->SetColor(Color(255, 255, 255, 32));
		g->DrawImage(Sexy::IMAGE_STORE_PACKETUPGRADE, aPosX - 7, aPosY + 7);
		if (theIsForHighlight)
		{
			g->SetDrawMode(Graphics::DRAWMODE_NORMAL);
			g->SetColorizeImages(false);
		}

		std::string aSlotText = PvzpReplaceNumberString("[STORE_UPGRADE_SLOTS]", "{SLOTS}", mApp->mPlayerInfo->mPurchases[STORE_ITEM_PACKET_UPGRADE] + 7);
		Rect aRect(aPosX, aPosY + 6, 55, 70);
		// STORE_USE_*_IMAGE_LABEL not checked: no localized image, always draw text.
		PvzpDrawStringWrapped(g, aSlotText, aRect, Sexy::FONT_HOUSEOFTERROR16, Color::White, DS_ALIGN_CENTER_VERTICAL_MIDDLE);
	}
	else if (theItemType == STORE_ITEM_POOL_CLEANER)
	{
		g->DrawImage(Sexy::IMAGE_ICON_POOLCLEANER, aPosX + 1, aPosY + 7);
	}
	else if (theItemType == STORE_ITEM_RAKE)
	{
		g->DrawImage(Sexy::IMAGE_ICON_RAKE, aPosX - 5, aPosY + 10);
	}
	else if (theItemType == STORE_ITEM_ROOF_CLEANER)
	{
		g->DrawImage(Sexy::IMAGE_ICON_ROOFCLEANER, aPosX, aPosY + 28);
	}
	else if (theItemType == STORE_ITEM_PLANT_IMITATER)
	{
		g->DrawImage(Sexy::IMAGE_IMITATERSEED, aPosX, aPosY);
	}
	else if (theItemType == STORE_ITEM_MUSHROOM_GARDEN)
	{
		g->DrawImage(Sexy::IMAGE_STORE_MUSHROOMGARDENICON, aPosX - 8, aPosY + 2);
	}
	else if (theItemType == STORE_ITEM_AQUARIUM_GARDEN)
	{
		g->DrawImage(Sexy::IMAGE_STORE_AQUARIUMGARDENICON, aPosX - 8, aPosY + 2);
	}
	else if (theItemType == STORE_ITEM_TREE_OF_WISDOM)
	{
		g->DrawImage(Sexy::IMAGE_STORE_TREEOFWISDOMICON, aPosX - 8, aPosY + 2);
	}
	else if (theItemType == STORE_ITEM_FIRSTAID)
	{
		g->DrawImage(Sexy::IMAGE_STORE_FIRSTAIDWALLNUTICON, aPosX - 1, aPosY + 13);
	}
	else if (theItemType == STORE_ITEM_PVZ)
	{
		g->DrawImage(Sexy::IMAGE_STORE_PVZICON, aPosX, aPosY - 9);
	}
	else if (theItemType == STORE_ITEM_TREE_FOOD)
	{
		g->DrawImage(Sexy::IMAGE_TREEFOOD, aPosX - 8, aPosY - 2);
	}
	else if (theItemType == STORE_ITEM_STINKY_THE_SNAIL)
	{
		g->DrawImage(Sexy::IMAGE_REANIM_STINKY_TURN3, aPosX - 24, aPosY + 14);
	}
	else if (theItemType == STORE_ITEM_GOLD_WATERINGCAN)
	{
		g->DrawImage(Sexy::IMAGE_WATERINGCANGOLD, aPosX - 14, aPosY - 4);
	}
	else if (theItemType == STORE_ITEM_FERTILIZER)
	{
		g->DrawImage(Sexy::IMAGE_FERTILIZER, aPosX - 11, aPosY - 2);
		PvzpDrawString(g, "x5", aPosX + 56, aPosY + 62, Sexy::FONT_HOUSEOFTERROR16, Color::White, DS_ALIGN_RIGHT);
	}
	else if (theItemType == STORE_ITEM_PHONOGRAPH)
	{
		g->DrawImage(Sexy::IMAGE_PHONOGRAPH, aPosX - 12, aPosY + 3);
	}
	else if (theItemType == STORE_ITEM_BUG_SPRAY)
	{
		g->DrawImage(Sexy::IMAGE_BUG_SPRAY, aPosX - 12, aPosY + 3);
		PvzpDrawString(g, "x5", aPosX + 56, aPosY + 62, Sexy::FONT_HOUSEOFTERROR16, Color::White, DS_ALIGN_RIGHT);
	}
	else if (theItemType == STORE_ITEM_GARDENING_GLOVE)
	{
		g->DrawImage(Sexy::IMAGE_ZEN_GARDENGLOVE, aPosX - 12, aPosY + 3);
	}
	else if (theItemType == STORE_ITEM_WHEEL_BARROW)
	{
		g->DrawImage(Sexy::IMAGE_ZEN_WHEELBARROW, aPosX - 12, aPosY + 3);
	}
	else if (IsPottedPlant(theItemType))
	{
		mApp->mZenGarden->DrawPottedPlantIcon(g, aPosX, aPosY, &mPottedPlantSpecs);
	}
	else
	{
		DrawSeedPacket(g, aPosX, aPosY, (SeedType)(theItemType + 40), SEED_NONE, 0, 255, false, false);
	}

	g->SetDrawMode(Graphics::DRAWMODE_NORMAL);
	g->SetColorizeImages(false);
}

void StoreScreen::DrawItem(Graphics* g, int theItemPosition, StoreItem theItemType)
{
	if (IsItemUnavailable(theItemType))
		return;

	DrawItemIcon(g, theItemPosition, theItemType, false);

	int aPosX, aPosY;
	GetStorePosition(theItemPosition, aPosX, aPosY);
	if (theItemType != STORE_ITEM_PVZ)
	{
		g->DrawImage(Sexy::IMAGE_STORE_PRICETAG, aPosX - 3, aPosY + 70);
		std::string aCostString = LawnApp::GetMoneyString(GetItemCost(theItemType));
		PvzpDrawString(g, aCostString, aPosX + 23, aPosY + 85, Sexy::FONT_BRIANNETOD12, Color::Black, DS_ALIGN_CENTER);
	}
	if (IsComingSoon(theItemType))
	{
		Rect aRect(aPosX, aPosY, 60, 70);
		if (theItemType == STORE_ITEM_PLANT_TWINSUNFLOWER || theItemType == STORE_ITEM_PACKET_UPGRADE)
		{
			aRect.mX -= 4;
		}
		// STORE_USE_*_IMAGE_LABEL not checked: no localized image, always draw text.
		PvzpDrawStringWrapped(g, "[COMING_SOON]", aRect, Sexy::FONT_HOUSEOFTERROR16, Color(255, 0, 0), DS_ALIGN_CENTER_VERTICAL_MIDDLE);
	}
	else if (IsItemSoldOut(theItemType))
	{
		Rect aRect(aPosX, aPosY, 50, 70);
		// STORE_USE_*_IMAGE_LABEL not checked: no localized image, always draw text.
		PvzpDrawStringWrapped(g, "[SOLD_OUT]", aRect, Sexy::FONT_HOUSEOFTERROR16, Color(255, 0, 0), DS_ALIGN_CENTER_VERTICAL_MIDDLE);
	}
	else if (mMouseOverItem == theItemType)
	{
		if (theItemType >= 0 && theItemType <= 8)
		{
			g->DrawImage(Sexy::IMAGE_SEEDPACKETFLASH, aPosX, aPosY);
		}
		else
		{
			DrawItemIcon(g, theItemPosition, theItemType, true);
		}
	}
}

void StoreScreen::Draw(Graphics* g)
{
	g->SetLinearBlend(true);
	mDrawnOnce = true;

	int aStoreSignPosY = PvzpAnimateCurve(50, 110, mStoreTime, -150, 0, CURVE_EASE_IN_OUT);
	if (mApp->IsNight())
	{
		g->DrawImage(Sexy::IMAGE_STORE_BACKGROUNDNIGHT, 0, 0);
	}
	else
	{
		g->DrawImage(Sexy::IMAGE_STORE_BACKGROUND, 0, 0);
	}

	if (!mHatchTimer && mHatchOpen)
	{
		g->DrawImage(Sexy::IMAGE_STORE_CAR, mShakeX + 196, mShakeY + 138);
		g->DrawImage(Sexy::IMAGE_STORE_HATCHBACKOPEN, mShakeX + 299, mShakeY);
		if (mApp->IsNight())
		{
			g->DrawImage(Sexy::IMAGE_STORE_CAR_NIGHT, mShakeX + 688, mShakeY + 193);
		}
	}
	else
	{
		g->DrawImage(Sexy::IMAGE_STORE_CARCLOSED, mShakeX + 196, mShakeY + 138);
		if (mApp->IsNight())
		{
			g->DrawImage(Sexy::IMAGE_STORE_CAR_NIGHT, mShakeX + 688, mShakeY + 193);
			g->DrawImage(Sexy::IMAGE_STORE_CARCLOSED_NIGHT, mShakeX + 337, mShakeY + 187);
		}
	}
	g->DrawImage(Sexy::IMAGE_STORE_SIGN, 285, aStoreSignPosY);

	Graphics gCrazyDave = Graphics(*g);
	gCrazyDave.mTransX -= 42.0f;
	gCrazyDave.mTransY += 68.0f;
	mApp->DrawCrazyDave(&gCrazyDave);

	if (!mHatchTimer && mHatchOpen)
	{
		for (int i = 0; i < MAX_PAGE_SPOTS; i++)
		{
			StoreItem aStoreItem = GetStoreItemType(i);
			if (aStoreItem != STORE_ITEM_INVALID)
			{
				DrawItem(g, i, aStoreItem);
			}
		}
	}

	g->DrawImage(Sexy::IMAGE_COINBANK, STORESCREEN_COINBANK_X, STORESCREEN_COINBANK_Y);
	g->SetColor(Color(180, 255, 90));
	g->SetFont(Sexy::FONT_CONTINUUMBOLD14);
	std::string aCoinLabel = mApp->GetMoneyString(mApp->mPlayerInfo->mCoins);
	g->DrawString(aCoinLabel, STORESCREEN_COINBANK_X + 116 - Sexy::FONT_CONTINUUMBOLD14->StringWidth(aCoinLabel), STORESCREEN_COINBANK_Y + 24);

	if (!mPrevButton->mDisabled)
	{
		int aNumPages = 0;
		for (StorePages aPage = STORE_PAGE_SLOT_UPGRADES; aPage < NUM_STORE_PAGES; aPage = (StorePages)(aPage + 1))
		{
			if (IsPageShown(aPage))
			{
				aNumPages++;
			}
		}

		std::string aPageString = PvzpReplaceNumberString(PvzpReplaceNumberString("[STORE_PAGE]", "{PAGE}", mPage + 1), "{NUM_PAGES}", aNumPages);
		PvzpDrawString(g, aPageString, STORESCREEN_PAGESTRING_X, STORESCREEN_PAGESTRING_Y, Sexy::FONT_BRIANNETOD12, Color(80, 80, 80), DS_ALIGN_CENTER);
	}
}

void StoreScreen::DrawOverlay(Graphics* g)
{
	for (Coin* aCoin : mCoins)
	{
		if (!aCoin->mDead)
		{
			aCoin->Draw(g);
		}
	}

	if (mGamepadFocusActive)
	{
		Rect aRect(0, 0, 0, 0);
		if (mGamepadFocusKind == 0)
		{
			int aX, aY;
			GetStorePosition(mGamepadSpot, aX, aY);
			aRect = Rect(aX, aY, 50, 87);
		}
		else if (mGamepadFocusKind == 1)
		{
			aRect = Rect(mBackButton->mX, mBackButton->mY, mBackButton->mWidth, mBackButton->mHeight);
		}
		else if (mGamepadFocusKind == 2)
		{
			aRect = Rect(mPrevButton->mX, mPrevButton->mY, mPrevButton->mWidth, mPrevButton->mHeight);
		}
		else if (mGamepadFocusKind == 3)
		{
			aRect = Rect(mNextButton->mX, mNextButton->mY, mNextButton->mWidth, mNextButton->mHeight);
		}

		if (aRect.mWidth > 0 && aRect.mHeight > 0)
		{
			if (mGamepadFocusCornerImages[0] == nullptr)
			{
				for (size_t i = 0; i < mGamepadFocusCornerImages.size(); ++i)
				{
					std::array<uint32_t, static_cast<size_t>(kGamepadFocusCornerWidth) * kGamepadFocusCornerHeight> aPixels{};
					std::copy_n(kGamepadFocusCornerPixels[i], aPixels.size(), aPixels.begin());
					auto aImage = std::make_unique<MemoryImage>(mApp);
					aImage->SetImageMode(true, true);
					aImage->SetBits(aPixels.data(), kGamepadFocusCornerWidth, kGamepadFocusCornerHeight, true);
					mGamepadFocusCornerImages[i] = std::move(aImage);
				}
			}

			constexpr int kFocusMargin = 3;
			const int aLeft = aRect.mX - kFocusMargin;
			const int aTop = aRect.mY - kFocusMargin;
			const int aRight = aRect.mX + aRect.mWidth + kFocusMargin;
			const int aBottom = aRect.mY + aRect.mHeight + kFocusMargin;
			g->DrawImage(mGamepadFocusCornerImages[0].get(), aLeft, aTop);
			g->DrawImage(mGamepadFocusCornerImages[1].get(), aRight - kGamepadFocusCornerWidth, aTop);
			g->DrawImage(mGamepadFocusCornerImages[2].get(), aLeft, aBottom - kGamepadFocusCornerHeight);
			g->DrawImage(mGamepadFocusCornerImages[3].get(), aRight - kGamepadFocusCornerWidth, aBottom - kGamepadFocusCornerHeight);
		}
	}
}

void StoreScreen::SetBubbleText(int theCrazyDaveMessage, int theTime, bool theClickToContinue)
{
	mApp->CrazyDaveTalkIndex(theCrazyDaveMessage);
	mBubbleCountDown = theTime;
	mBubbleClickToContinue = theClickToContinue;
}

void StoreScreen::UpdateMouse()
{
	mMouseOverItem = STORE_ITEM_INVALID;
	if (mStoreTime < 120 || mBubbleClickToContinue || mHatchTimer > 0 || mWaitForDialog) return;
	int aMouseX = mApp->mWidgetManager->mLastMouseX - mX, aMouseY = mApp->mWidgetManager->mLastMouseY - mY;
	bool aShowFinger = false;
	for (int aItemPos = 0; aItemPos < MAX_PAGE_SPOTS; aItemPos++)
	{
		StoreItem aItemType = GetStoreItemType(aItemPos);
		if (aItemType != STORE_ITEM_INVALID && !IsItemUnavailable(aItemType))
		{
			int aItemX, aItemY;
			GetStorePosition(aItemPos, aItemX, aItemY);
			if (Rect(aItemX, aItemY, 50, 87).Contains(aMouseX, aMouseY))
			{
				mMouseOverItem = aItemType;
				int aMessageIndex = -1;
				switch (aItemType)
				{
				case STORE_ITEM_PLANT_GATLINGPEA:       aMessageIndex = 2000;                           break;
				case STORE_ITEM_PLANT_TWINSUNFLOWER:    aMessageIndex = 2001;                           break;
				case STORE_ITEM_PLANT_GLOOMSHROOM:      aMessageIndex = 2002;                           break;
				case STORE_ITEM_PLANT_CATTAIL:          aMessageIndex = 2003;                           break;
				case STORE_ITEM_PLANT_WINTERMELON:      aMessageIndex = 2004;                           break;
				case STORE_ITEM_PLANT_GOLD_MAGNET:      aMessageIndex = 2005;                           break;
				case STORE_ITEM_PLANT_SPIKEROCK:        aMessageIndex = 2006;                           break;
				case STORE_ITEM_PLANT_COBCANNON:        aMessageIndex = 2007;                           break;
				case STORE_ITEM_PLANT_IMITATER:         aMessageIndex = 2008;                           break;
				case STORE_ITEM_BONUS_LAWN_MOWER:       aMessageIndex = 2009;                           break;
				case STORE_ITEM_POTTED_MARIGOLD_1:
				case STORE_ITEM_POTTED_MARIGOLD_2:
				case STORE_ITEM_POTTED_MARIGOLD_3:      aMessageIndex = 2010;                           break;
				case STORE_ITEM_GOLD_WATERINGCAN:       aMessageIndex = 2019;                           break;
				case STORE_ITEM_FERTILIZER:             aMessageIndex = 2020;                           break;
				case STORE_ITEM_BUG_SPRAY:              aMessageIndex = 2022;                           break;
				case STORE_ITEM_PHONOGRAPH:             aMessageIndex = 2021;                           break;
				case STORE_ITEM_GARDENING_GLOVE:        aMessageIndex = 2023;                           break;
				case STORE_ITEM_MUSHROOM_GARDEN:        aMessageIndex = 2032;                           break;
				case STORE_ITEM_WHEEL_BARROW:           aMessageIndex = 2024;                           break;
				case STORE_ITEM_STINKY_THE_SNAIL:       aMessageIndex = 2025;                           break;
				case STORE_ITEM_PACKET_UPGRADE:
					aMessageIndex = std::clamp(static_cast<int>(mApp->mPlayerInfo->mPurchases[STORE_ITEM_PACKET_UPGRADE]) + 2011, 2011, 2014);
					break;
				case STORE_ITEM_POOL_CLEANER:           aMessageIndex = 2026;                           break;
				case STORE_ITEM_ROOF_CLEANER:           aMessageIndex = 2027;                           break;
				case STORE_ITEM_RAKE:                   aMessageIndex = 2028;                           break;
				case STORE_ITEM_AQUARIUM_GARDEN:        aMessageIndex = 2029;                           break;
				case STORE_ITEM_CHOCOLATE:                                                              break;
				case STORE_ITEM_TREE_OF_WISDOM:         aMessageIndex = 2030;                           break;
				case STORE_ITEM_TREE_FOOD:              aMessageIndex = 2031;                           break;
				case STORE_ITEM_FIRSTAID:               aMessageIndex = 2033;                           break;
				case STORE_ITEM_PVZ:                    aMessageIndex = 2034;                           break;
				default:                                PVZP_ASSERT(false);                              break;
				}
				if (mApp->mCrazyDaveMessageIndex != aMessageIndex)
					SetBubbleText(aMessageIndex, 100, false);
				else mBubbleCountDown = 100;
				if (IsFullVersionOnly(aItemType) || (!IsItemSoldOut(aItemType) && !IsItemUnavailable(aItemType) && !IsComingSoon(aItemType)))
					aShowFinger = true;
				break;
			}
		}
	}

	mApp->SetCursor(mBackButton->mIsOver || mPrevButton->mIsOver || mNextButton->mIsOver || aShowFinger ? CURSOR_HAND : CURSOR_POINTER);
}

void StoreScreen::StorePreload()
{
	ReanimatorEnsureDefinitionLoaded(REANIM_CRAZY_DAVE, true);
	ReanimatorEnsureDefinitionLoaded(REANIM_ZENGARDEN_FERTILIZER, true);
	mApp->CrazyDaveEnter();

	Plant::PreloadPlantResources(SeedType::SEED_GARLIC);
	Plant::PreloadPlantResources(SeedType::SEED_TWINSUNFLOWER);

	if (mApp->HasFinishedAdventure())
	{
		Plant::PreloadPlantResources(SeedType::SEED_GLOOMSHROOM);
		Plant::PreloadPlantResources(SeedType::SEED_CATTAIL);
		Plant::PreloadPlantResources(SeedType::SEED_WINTERMELON);
		Plant::PreloadPlantResources(SeedType::SEED_GOLD_MAGNET);
		Plant::PreloadPlantResources(SeedType::SEED_SPIKEROCK);
		Plant::PreloadPlantResources(SeedType::SEED_COBCANNON);
		Plant::PreloadPlantResources(SeedType::SEED_IMITATER);
	}
}

bool StoreScreen::CanInteractWithButtons()
{
	return mStoreTime >= 120 && !mBubbleClickToContinue && mHatchTimer <= 0 && !mWaitForDialog;
}

void StoreScreen::Update()
{
	mApp->mMusic->MakeSureMusicIsPlaying(MUSIC_TUNE_TITLE_CRAZY_DAVE_MAIN_THEME);
	mApp->UpdateCrazyDave();

	for (Coin* aCoin : mCoins)
	{
		if (!aCoin->mDead)
		{
			aCoin->Update();
		}
	}

	if (mWaitForDialog)
		return;

	if (mApp->mCrazyDaveState == CRAZY_DAVE_OFF)
	{
		// demo sessions preload by update tick instead of the frame-scheduled mDrawnOnce
		bool aShouldPreload = mApp->IsInDemoMode() ? (mApp->mUpdateCount - mAddedAtUpdateCount >= 2U) : mDrawnOnce;
		if (aShouldPreload)
		{
			StorePreload();
		}
		return;
	}

	mStoreTime++;
	if (mApp->mCrazyDaveState != CRAZY_DAVE_OFF && mApp->mCrazyDaveState != CRAZY_DAVE_ENTERING)
	{
		if (mHatchTimer > 0)
		{
			mHatchTimer--;
			mBackButton->mX -= mShakeX;
			mBackButton->mY -= mShakeY;
			mPrevButton->mX -= mShakeX;
			mPrevButton->mY -= mShakeY;
			mNextButton->mX -= mShakeX;
			mNextButton->mY -= mShakeY;

			/*
            if (mHatchTimer <= 35)
            {
                if (mHatchTimer == 0)
                {
                    EnableButtons(true);
                }
                mShakeY = 0;
            }
            else
            {
                mShakeY = RandRangeInt(1, 3);
            }
            mShakeX = 0;
            */

			if (mHatchTimer == 0)
			{
				EnableButtons(true);
				mShakeX = 0;
				mShakeY = 0;
			}
			else
			{
				mShakeX = 0;
				if (mHatchTimer > 35)
				{
					mShakeY = RandRangeInt(1, 3);
				}
				else
				{
					mShakeY = 0;
				}
			}

			mBackButton->mX += mShakeX;
			mBackButton->mY += mShakeY;
			mPrevButton->mX += mShakeX;
			mPrevButton->mY += mShakeY;
			mNextButton->mX += mShakeX;
			mNextButton->mY += mShakeY;
		}
		else if (mStartDialog != -1)
		{
			SetBubbleText(mStartDialog, 0, true);
			mStartDialog = -1;
		}
		else if (!mBubbleClickToContinue)
		{
			if (mBubbleCountDown > 0)
			{
				mBubbleCountDown--;
				if (mBubbleCountDown == 0)
				{
					if (mApp->mSoundSystem->IsFoleyPlaying(FOLEY_CRAZY_DAVE_SHORT) ||
						mApp->mSoundSystem->IsFoleyPlaying(FOLEY_CRAZY_DAVE_LONG) ||
						mApp->mSoundSystem->IsFoleyPlaying(FOLEY_CRAZY_DAVE_EXTRA_LONG))
					{
						mBubbleCountDown = 1;
					}
					else
					{
						mApp->CrazyDaveStopTalking();
					}
				}
			}
			else
			{
				mAmbientSpeechCountDown--;
				if (mAmbientSpeechCountDown <= 0)
				{
					PvzpWeightedArray aPickArray[4];
					for (int i = 0; i < 4; i++)
					{
						int aMessage = 2015 + i;
						aPickArray[i].mItem = aMessage;
						if (mPreviousAmbientSpeechIndex == aMessage)
						{
							aPickArray[i].mWeight = 0;
						}
						else if (i == 3)
						{
							aPickArray[i].mWeight = mApp->HasFinishedAdventure() ? 20 : 0;
						}
						else
						{
							aPickArray[i].mWeight = 100;
						}
					}

					int aDaveMessage = static_cast<int>(PvzpPickFromWeightedArray(aPickArray, 4));
					mPreviousAmbientSpeechIndex = aDaveMessage;
					SetBubbleText(aDaveMessage, 800, false);
					mAmbientSpeechCountDown = RandRangeInt(500, 1000);
				}
			}
		}
	}

	UpdateMouse();
	const Sexy::GamepadState* aGamepadState = nullptr;
	if (mApp->GetDialogCount() == 1 && mApp->mGamepadManager != nullptr)
		aGamepadState = mApp->mGamepadManager->GetPrimaryState();
	UpdateGamepad(aGamepadState);
	// store opened in trial mode and now unlocked: the player just purchased the full version
	if (CanInteractWithButtons() && mTrialLockedWhenStoreOpened && !mApp->IsTrialStageLocked())
	{
		mPurchasedFullVersion = true;
		mResult = Dialog::ID_OK;
	}
	else
	{
		Widget::Update();
		MarkDirty();
	}
}

void StoreScreen::AddedToManager(WidgetManager* theWidgetManager)
{
	WidgetContainer::AddedToManager(theWidgetManager);
	AddWidget(mBackButton.get());
	AddWidget(mPrevButton.get());
	AddWidget(mNextButton.get());
	AddWidget(mOverlayWidget.get());
}

void StoreScreen::RemovedFromManager(WidgetManager* theWidgetManager)
{
	WidgetContainer::RemovedFromManager(theWidgetManager);
	RemoveWidget(mBackButton.get());
	RemoveWidget(mPrevButton.get());
	RemoveWidget(mNextButton.get());
	RemoveWidget(mOverlayWidget.get());
	mApp->CrazyDaveDie();
}

void StoreScreen::ButtonPress(int theId)
{
	if (theId != StoreScreen::StoreScreen_Prev && theId != StoreScreen::StoreScreen_Next)
		mApp->PlaySample(Sexy::SOUND_BUTTONCLICK);
}

bool StoreScreen::IsPageShown(StorePages thePage)
{
	// trial mode only shows the default page
	if (mApp->IsTrialStageLocked()) return thePage == STORE_PAGE_SLOT_UPGRADES;
	// finishing adventure unlocks all pages
	if (mApp->HasFinishedAdventure()) return true;
	// the plant upgrades page requires reaching adventure 5-2 (level 42)
	if (thePage == STORE_PAGE_PLANT_UPGRADES) return mApp->mPlayerInfo->mLevel >= 42;
	// the zen garden page requires reaching adventure 5-5 (level 45)
	if (thePage == STORE_PAGE_ZEN1) return mApp->mPlayerInfo->mLevel >= 45;
	// hide the Tree of Wisdom page until adventure is finished
	return thePage != STORE_PAGE_ZEN2;
}

void StoreScreen::ButtonDepress(int theId)
{
	if (theId == StoreScreen::StoreScreen_Back)
		mResult = 1000;
	else if (theId == StoreScreen::StoreScreen_Prev || theId == StoreScreen::StoreScreen_Next)
	{
		mHatchTimer = 50;
		mApp->PlaySample(Sexy::SOUND_HATCHBACK_CLOSE);
		mBubbleCountDown = 0;
		mApp->CrazyDaveStopTalking();
		EnableButtons(false);
		do
		{
			if (theId == StoreScreen::StoreScreen_Prev)
			{
				mPage = (StorePages)(mPage - 1);
				if (mPage < STORE_PAGE_SLOT_UPGRADES)
				{
					mPage = STORE_PAGE_ZEN2;
				}
			}
			else
			{
				mPage = (StorePages)(mPage + 1);
				if (mPage >= NUM_STORE_PAGES)
				{
					mPage = STORE_PAGE_SLOT_UPGRADES;
				}
			}
		} while (!IsPageShown(mPage));
	}
}

void StoreScreen::KeyDown(KeyCode theKey)
{
	if (theKey == KeyCode::KEYCODE_ESCAPE)
	{
		ButtonDepress(StoreScreen::StoreScreen_Back);
		return;
	}

	if (mBubbleClickToContinue && (theKey == KeyCode::KEYCODE_SPACE || theKey == KeyCode::KEYCODE_RETURN))
	{
		AdvanceCrazyDaveDialog();
		return;
	}

	Dialog::KeyDown(theKey);
}

int StoreScreen::GetItemCost(StoreItem theStoreItem)
{
	if (theStoreItem == STORE_ITEM_BONUS_LAWN_MOWER)    return gLawnApp->mPlayerInfo->mPurchases[STORE_ITEM_BONUS_LAWN_MOWER] ? 500 : 200;
	switch (theStoreItem)
	{
	case STORE_ITEM_PLANT_GATLINGPEA:                   return 500;
	case STORE_ITEM_PLANT_TWINSUNFLOWER:                return 500;
	case STORE_ITEM_PLANT_GLOOMSHROOM:                  return 750;
	case STORE_ITEM_PLANT_CATTAIL:                      return 1000;
	case STORE_ITEM_PLANT_WINTERMELON:                  return 1000;
	case STORE_ITEM_PLANT_GOLD_MAGNET:                  return 300;
	case STORE_ITEM_PLANT_SPIKEROCK:                    return 750;
	case STORE_ITEM_PLANT_COBCANNON:                    return 2000;
	case STORE_ITEM_PLANT_IMITATER:                     return 3000;
	case STORE_ITEM_POTTED_MARIGOLD_1:                  return 250;
	case STORE_ITEM_POTTED_MARIGOLD_2:                  return 250;
	case STORE_ITEM_POTTED_MARIGOLD_3:                  return 250;
	case STORE_ITEM_GOLD_WATERINGCAN:                   return 1000;
	case STORE_ITEM_FERTILIZER:                         return 75;
	case STORE_ITEM_BUG_SPRAY:                          return 100;
	case STORE_ITEM_PHONOGRAPH:                         return 1500;
	case STORE_ITEM_GARDENING_GLOVE:                    return 100;
	case STORE_ITEM_MUSHROOM_GARDEN:                    return 3000;
	case STORE_ITEM_WHEEL_BARROW:                       return 20;
	case STORE_ITEM_STINKY_THE_SNAIL:                   return 300;
	case STORE_ITEM_PACKET_UPGRADE:
	{
		int aPurchase = gLawnApp->mPlayerInfo->mPurchases[STORE_ITEM_PACKET_UPGRADE];
		return aPurchase == 0 ? 75 : aPurchase == 1 ? 500 : aPurchase == 2 ? 2000 : 8000;
	}
	case STORE_ITEM_POOL_CLEANER:                       return 100;
	case STORE_ITEM_ROOF_CLEANER:                       return 300;
	case STORE_ITEM_RAKE:                               return 20;
	case STORE_ITEM_AQUARIUM_GARDEN:                    return 3000;
	case STORE_ITEM_TREE_OF_WISDOM:                     return 1000;
	case STORE_ITEM_TREE_FOOD:                          return 250;
	case STORE_ITEM_FIRSTAID:                           return 200;
	default: PVZP_ASSERT(false);                              return 0;
	}
}

bool StoreScreen::CanAffordItem(StoreItem theStoreItem)
{
	return mApp->mPlayerInfo->mCoins >= GetItemCost(theStoreItem);
}

void StoreScreen::PurchaseItem(StoreItem theStoreItem)
{
	mApp->SetCursor(CURSOR_POINTER);
	mBubbleCountDown = 0;
	mApp->CrazyDaveStopTalking();
	if (!CanAffordItem(theStoreItem))
	{
		// the localization key names for this dialog are wrong
		Dialog* aDialog = mApp->DoDialog(DIALOG_NOT_ENOUGH_MONEY, true,
			mApp->GetString("NOT_ENOUGH_MONEY", "Not enough money"),
			mApp->GetString("CANNOT_AFFORD_ITEM",
				"You can't afford this item yet. Earn more coins by killing zombies!"),
			"[DIALOG_BUTTON_OK]", BUTTONS_FOOTER);
		mWaitForDialog = true;
		aDialog->WaitForResult(true);
		mWaitForDialog = false;
	}
	else
	{
		LawnDialog* aComfirmDialog = (LawnDialog*)mApp->DoDialog(
			DIALOG_STORE_PURCHASE,
			true,
			mApp->GetString("BUY_ITEM_HEADER", "Buy this item?"),
			mApp->GetString("BUY_ITEM", "Are you sure you want to buy this item?"),
			"",
			BUTTONS_YES_NO
		);
		aComfirmDialog->mLawnYesButton->SetLabel("[DIALOG_BUTTON_YES]");
		aComfirmDialog->mLawnNoButton->SetLabel("[DIALOG_BUTTON_NO]");

		mWaitForDialog = true;
		int aComfirmResult = aComfirmDialog->WaitForResult(true);
		mWaitForDialog = false;

		if (aComfirmResult == ID_OK)
		{
			mApp->mPlayerInfo->AddCoins(-GetItemCost(theStoreItem));
			if (theStoreItem == STORE_ITEM_PACKET_UPGRADE)
			{
				++mApp->mPlayerInfo->mPurchases[theStoreItem];
				std::string aDialogLines = mApp->GetFormattedString(
					"NOW_YOU_CAN_CHOOSE_X_SEEDS", "Now you can choose to take %d seeds with you per level!",
					6 + mApp->mPlayerInfo->mPurchases[theStoreItem]);
				Dialog* aDialog = mApp->DoDialog(DIALOG_UPGRADED, true, mApp->GetString("MORE_SLOTS", "More slots!"), aDialogLines, "[DIALOG_BUTTON_OK]", BUTTONS_FOOTER);

				mWaitForDialog = true;
				aDialog->WaitForResult(true);
				mWaitForDialog = false;

				if (mApp->mBoard)
				{
					mApp->mBoard->mSeedBank->UpdateWidth();
				}
			}
			else if (theStoreItem == STORE_ITEM_BONUS_LAWN_MOWER)
			{
				mApp->mPlayerInfo->mPurchases[theStoreItem]++;
			}
			else if (theStoreItem == STORE_ITEM_RAKE)
			{
				mApp->mPlayerInfo->mPurchases[theStoreItem] = 3;
			}
			else if (theStoreItem == STORE_ITEM_STINKY_THE_SNAIL)
			{
				uint32_t aTime = static_cast<uint32_t>(mApp->GetNowTime());
				if (aTime == 0) aTime = 1;
				mApp->mPlayerInfo->mPurchases[theStoreItem] = aTime;
			}
			else if (theStoreItem == STORE_ITEM_FERTILIZER || theStoreItem == STORE_ITEM_BUG_SPRAY)
			{
				if (mApp->mPlayerInfo->mPurchases[theStoreItem] < PURCHASE_COUNT_OFFSET)
				{
					mApp->mPlayerInfo->mPurchases[theStoreItem] = PURCHASE_COUNT_OFFSET;
				}
				mApp->mPlayerInfo->mPurchases[theStoreItem] += 5;
			}
			else if (theStoreItem == STORE_ITEM_TREE_FOOD)
			{
				if (mApp->mPlayerInfo->mPurchases[theStoreItem] < PURCHASE_COUNT_OFFSET)
				{
					mApp->mPlayerInfo->mPurchases[theStoreItem] = PURCHASE_COUNT_OFFSET;
				}
				mApp->mPlayerInfo->mPurchases[theStoreItem]++;
			}
			else if (theStoreItem == STORE_ITEM_TREE_OF_WISDOM)
			{
				mApp->mPlayerInfo->mPurchases[theStoreItem] = 1;
				mApp->mPlayerInfo->mChallengeRecords[GAMEMODE_TREE_OF_WISDOM - GAMEMODE_SURVIVAL_NORMAL_STAGE_1] = 1;

				LawnDialog* aDialog = (LawnDialog*)mApp->DoDialog(
					DIALOG_STORE_PURCHASE,
					true,
					"[VISIT_TREE_HEADER]",
					"[VISIT_TREE_BODY]",
					"",
					BUTTONS_YES_NO
				);
				aDialog->mLawnYesButton->SetLabel("[DIALOG_BUTTON_YES]");
				aDialog->mLawnNoButton->SetLabel("[DIALOG_BUTTON_NO]");

				mWaitForDialog = true;
				int aResult = aDialog->WaitForResult(true);
				mWaitForDialog = false;

				if (aResult == ID_OK)
				{
					mGoToTreeNow = true;
					mResult = aResult;
				}
			}
			else if (IsPottedPlant(theStoreItem))
			{
				mApp->mZenGarden->AddPottedPlant(&mPottedPlantSpecs);
				mPottedPlantSpecs.InitializePottedPlant(SEED_MARIGOLD);
				mPottedPlantSpecs.mDrawVariation = (DrawVariation)RandRangeInt(VARIATION_MARIGOLD_WHITE, VARIATION_MARIGOLD_LIGHT_GREEN);
				mApp->mPlayerInfo->mPurchases[theStoreItem] = GetCurrentDaysSince2000(mApp->GetNowTime());
			}
			else
			{
				PVZP_ASSERT(theStoreItem >= STORE_ITEM_PLANT_GATLINGPEA && theStoreItem < (StoreItem)MAX_PURCHASES);
				mApp->mPlayerInfo->mPurchases[theStoreItem] = 1;
			}

			if (theStoreItem == STORE_ITEM_FIRSTAID)
			{
				SetBubbleText(3400, 800, false);
			}

			if (mApp->mSeedChooserScreen)
			{
				mApp->mSeedChooserScreen->UpdateAfterPurchase();
			}

			// Only give the achievement if the player bought a plant and has all plants purchased
			bool aGiveAchievement = theStoreItem >= STORE_ITEM_PLANT_GATLINGPEA && theStoreItem <= STORE_ITEM_PLANT_IMITATER;
			if (aGiveAchievement) {
				for (int aSeedType = SeedType::SEED_GATLINGPEA; aSeedType <= SeedType::SEED_IMITATER; aSeedType++) {
					if (!mApp->HasSeedType(SeedType(aSeedType)))
						aGiveAchievement = false;
				}
			}

			if (aGiveAchievement) {
				ReportAchievement::GiveAchievement(mApp, Morticulturalist, aGiveAchievement);
				SetBubbleText(4000, 800, false);
			}

			mApp->WriteCurrentUserConfig();
		}
	}
}

void StoreScreen::AdvanceCrazyDaveDialog()
{
	if (!mBubbleClickToContinue)
		return;

	// "Hey neighbor! I've got some new things to sell!"
	if (mApp->mCrazyDaveMessageIndex == 3100)
	{
		mHatchTimer = 150;
		mHatchOpen = true;
		mApp->PlaySample(Sexy::SOUND_HATCHBACK_OPEN);
	}
	if (!mApp->AdvanceCrazyDaveText())
	{
		mApp->CrazyDaveStopTalking();
		mBubbleClickToContinue = false;
		mBubbleCountDown = 500;
		if (mHatchTimer == 0)
		{
			EnableButtons(true);
		}
	}
	else
	{
		SetBubbleText(mApp->mCrazyDaveMessageIndex, 0, true);
	}

	int aMessage = mApp->mCrazyDaveMessageIndex;
	if (aMessage == 303 || aMessage == 606 || aMessage == 2601)
	{
		mHatchTimer = 150;
		mHatchOpen = true;
		mApp->PlaySample(Sexy::SOUND_HATCHBACK_OPEN);
	}
	else if (aMessage == 603)
	{
		mApp->mPlayerInfo->mNeedsMagicTacoReward = false;
		mApp->WriteCurrentUserConfig();
		mApp->PlaySample(Sexy::SOUND_DIAMOND);
		Coin* aCoin = mCoins.DataArrayAlloc();
		aCoin->CoinInitialize(80, 520, COIN_DIAMOND, COIN_MOTION_FROM_PRESENT);
		aCoin->mVelX = 0;
		aCoin->mVelY = -5;
	}
	else if (aMessage == 902 || aMessage == 1002)
	{
		mApp->mPlayerInfo->AddCoins(100);
	}
}

void StoreScreen::MouseDown(int x, int y, [[maybe_unused]] int theClickCount)
{
	mGamepadFocusActive = false;
	if (mBubbleClickToContinue)
	{
		AdvanceCrazyDaveDialog();
		return;
	}
	if (!CanInteractWithButtons()) return;
	for (int aItemPos = 0; aItemPos < MAX_PAGE_SPOTS; aItemPos++)
	{
		StoreItem aItemType = GetStoreItemType(aItemPos);
		if (aItemType == STORE_ITEM_INVALID) continue;
		int aItemX, aItemY;
		GetStorePosition(aItemPos, aItemX, aItemY);
		if (Rect(aItemX, aItemY, 50, 87).Contains(x, y))
		{
			if (IsFullVersionOnly(aItemType))
			{
				mWaitForDialog = true;
				mApp->LawnMessageBox(DIALOG_MESSAGE, "[GET_FULL_VERSION_TITLE]", "[FULL_VERSION_TO_BUY]", "[DIALOG_BUTTON_OK]", "", BUTTONS_FOOTER);
				mWaitForDialog = false;
			}
			else if (aItemType == STORE_ITEM_PVZ)
			{
				mWaitForDialog = true;
				mApp->LawnMessageBox(
					DIALOG_MESSAGE, "[BUY_PVZ_TITLE]", "[BUY_PVZ_BODY]", "[GET_FULL_VERSION_YES_BUTTON]", "[GET_FULL_VERSION_NO_BUTTON]", BUTTONS_YES_NO);
				mWaitForDialog = false;
			}
			else if(!IsItemSoldOut(aItemType) && !IsItemUnavailable(aItemType) && !IsComingSoon(aItemType))
				PurchaseItem(aItemType);
			break;
		}
	}
}

void StoreScreen::EnableButtons(bool theEnable)
{
	if (mEasyBuyingCheat || IsPageShown(STORE_PAGE_PLANT_UPGRADES) || !theEnable)
	{
		mNextButton->mMouseVisible = theEnable;
		mNextButton->SetDisabled(!theEnable);
		mPrevButton->mMouseVisible = theEnable;
		mPrevButton->SetDisabled(!theEnable);
	}
	mBackButton->mMouseVisible = theEnable;
	mBackButton->SetDisabled(!theEnable);
}

void StoreScreen::SetupForIntro(int theDialogIndex)
{
	mStartDialog = theDialogIndex;
	mHatchOpen = false;
	mBackButton->mLabel = PvzpStringTranslate("[STORE_NEXT_LEVEL_BUTTON]");
	EnableButtons(false);
}

void StoreScreen::UpdateGamepad(const Sexy::GamepadState* theState)
{
	if (theState == nullptr)
	{
		mGamepadActive = false;
		mGamepadSuppressUntilNeutral = false;
		mGamepadSouthHeld = false;
		mGamepadEastHeld = false;
		mGamepadPrevHeld = false;
		mGamepadNextHeld = false;
		mGamepadDirection = -1;
		mGamepadStickDirection = -1;
		return;
	}

	if (!mGamepadActive)
	{
		mGamepadActive = true;
		mGamepadSuppressUntilNeutral = true;
		mGamepadSouthHeld = false;
		mGamepadEastHeld = false;
		mGamepadPrevHeld = false;
		mGamepadNextHeld = false;
		mGamepadDirection = -1;
		mGamepadStickDirection = -1;
	}

	if (mApp->mWidgetManager != nullptr)
	{
		const int aMouseX = mApp->mWidgetManager->mLastMouseX;
		const int aMouseY = mApp->mWidgetManager->mLastMouseY;
		if (!mGamepadHasMouseSample)
		{
			mGamepadHasMouseSample = true;
			mGamepadLastMouseX = aMouseX;
			mGamepadLastMouseY = aMouseY;
		}
		else if (aMouseX != mGamepadLastMouseX || aMouseY != mGamepadLastMouseY)
		{
			// Mouse hover still wins while the mouse is being moved.
			mGamepadFocusActive = false;
			mGamepadLastMouseX = aMouseX;
			mGamepadLastMouseY = aMouseY;
		}
	}

	const bool aSouth = theState->buttons[GamepadButtonIndex(GamepadButton::South)];
	const bool aEast = theState->buttons[GamepadButtonIndex(GamepadButton::East)];
	const bool aBack = theState->buttons[GamepadButtonIndex(GamepadButton::Back)];
	const bool aPrev = theState->buttons[GamepadButtonIndex(GamepadButton::LeftBumper)];
	const bool aNext = theState->buttons[GamepadButtonIndex(GamepadButton::RightBumper)];
	const bool aDpadUp = theState->buttons[GamepadButtonIndex(GamepadButton::DpadUp)];
	const bool aDpadDown = theState->buttons[GamepadButtonIndex(GamepadButton::DpadDown)];
	const bool aDpadLeft = theState->buttons[GamepadButtonIndex(GamepadButton::DpadLeft)];
	const bool aDpadRight = theState->buttons[GamepadButtonIndex(GamepadButton::DpadRight)];
	const float aX = theState->axes[GamepadAxisIndex(GamepadAxis::LeftX)];
	const float aY = theState->axes[GamepadAxisIndex(GamepadAxis::LeftY)];
	const float aStickMagnitude = std::max(std::abs(aX), std::abs(aY));
	bool aNeutral = !aSouth && !aEast && !aBack && !aPrev && !aNext
		&& !aDpadUp && !aDpadDown && !aDpadLeft && !aDpadRight
		&& aStickMagnitude <= 0.35f;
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
		if (mGamepadStickDirection < 0)
		{
			if (aStickMagnitude >= 0.55f)
			{
				if (std::abs(aX) >= std::abs(aY))
					mGamepadStickDirection = aX > 0.0f ? 1 : 3;
				else
					mGamepadStickDirection = aY > 0.0f ? 0 : 2;
			}
		}
		else if (aStickMagnitude <= 0.35f)
		{
			mGamepadStickDirection = -1;
		}
		else if (aStickMagnitude >= 0.55f)
		{
			if (std::abs(aX) >= std::abs(aY))
				mGamepadStickDirection = aX > 0.0f ? 1 : 3;
			else
				mGamepadStickDirection = aY > 0.0f ? 0 : 2;
		}
		aDirection = mGamepadStickDirection;
	}

	const bool aSouthPressed = aSouth && !mGamepadSouthHeld;
	const bool aEastPressed = (aEast || aBack) && !mGamepadEastHeld;
	const bool aPrevPressed = aPrev && !mGamepadPrevHeld;
	const bool aNextPressed = aNext && !mGamepadNextHeld;
	mGamepadSouthHeld = aSouth;
	mGamepadEastHeld = aEast || aBack;
	mGamepadPrevHeld = aPrev;
	mGamepadNextHeld = aNext;

	if (aSouth || aEast || aBack || aPrev || aNext || aDirection >= 0)
		mGamepadFocusActive = true;

	struct GamepadFocusTarget
	{
		int kind;
		int spot;
		Rect rect;
	};
	auto aCollectFocusTargets = [this]()
	{
		std::vector<GamepadFocusTarget> aTargets;
		for (int i = 0; i < MAX_PAGE_SPOTS; ++i)
		{
			const StoreItem aItemType = GetStoreItemType(i);
			if (aItemType == STORE_ITEM_INVALID || IsItemUnavailable(aItemType))
				continue;
			int aX, aY;
			GetStorePosition(i, aX, aY);
			aTargets.push_back({ 0, i, Rect(aX, aY, 50, 87) });
		}
		if (!mBackButton->mDisabled)
			aTargets.push_back({ 1, 0, Rect(mBackButton->mX, mBackButton->mY, mBackButton->mWidth, mBackButton->mHeight) });
		if (!mPrevButton->mDisabled)
			aTargets.push_back({ 2, 0, Rect(mPrevButton->mX, mPrevButton->mY, mPrevButton->mWidth, mPrevButton->mHeight) });
		if (!mNextButton->mDisabled)
			aTargets.push_back({ 3, 0, Rect(mNextButton->mX, mNextButton->mY, mNextButton->mWidth, mNextButton->mHeight) });
		return aTargets;
	};

	auto aHighlightFocus = [this]()
	{
		if (!mGamepadFocusActive)
			return;
		const bool aBack = mGamepadFocusKind == 1;
		const bool aPrev = mGamepadFocusKind == 2;
		const bool aNext = mGamepadFocusKind == 3;
		mBackButton->mIsOver = aBack;
		mPrevButton->mIsOver = aPrev;
		mNextButton->mIsOver = aNext;
		if (mGamepadFocusKind == 0)
		{
			const StoreItem aItemType = GetStoreItemType(mGamepadSpot);
			if (aItemType != STORE_ITEM_INVALID && !IsItemUnavailable(aItemType))
				mMouseOverItem = aItemType;
		}
		else
		{
			mMouseOverItem = STORE_ITEM_INVALID;
		}
	};

	if (aEastPressed)
	{
		ButtonDepress(StoreScreen::StoreScreen_Back);
		return;
	}

	if (mBubbleClickToContinue)
	{
		if (aSouthPressed)
			AdvanceCrazyDaveDialog();
		return;
	}

	if (!CanInteractWithButtons())
		return;

	if (aPrevPressed || aNextPressed)
	{
		ButtonDepress(aPrevPressed ? StoreScreen::StoreScreen_Prev : StoreScreen::StoreScreen_Next);
		mGamepadSpot = 0;
		mGamepadFocusKind = 0;
		for (int i = 0; i < MAX_PAGE_SPOTS; ++i)
		{
			const StoreItem aItemType = GetStoreItemType(i);
			if (aItemType != STORE_ITEM_INVALID && !IsItemUnavailable(aItemType))
			{
				mGamepadSpot = i;
				break;
			}
		}
		aHighlightFocus();
		return;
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
			const auto aTargets = aCollectFocusTargets();
			const GamepadFocusTarget* aCurrent = nullptr;
			for (const GamepadFocusTarget& aTarget : aTargets)
			{
				if (aTarget.kind == mGamepadFocusKind && aTarget.spot == mGamepadSpot)
				{
					aCurrent = &aTarget;
					break;
				}
			}
			if (aCurrent == nullptr)
			{
				if (!aTargets.empty())
				{
					mGamepadFocusKind = aTargets.front().kind;
					mGamepadSpot = aTargets.front().spot;
				}
				aHighlightFocus();
				return;
			}

			const double aCurrentX = aCurrent->rect.mX + aCurrent->rect.mWidth / 2.0;
			const double aCurrentY = aCurrent->rect.mY + aCurrent->rect.mHeight / 2.0;
			const GamepadFocusTarget* aBest = nullptr;
			double aBestScore = 0.0;
			for (const GamepadFocusTarget& aTarget : aTargets)
			{
				if (aTarget.kind == aCurrent->kind && aTarget.spot == aCurrent->spot)
					continue;
				const double aCandidateX = aTarget.rect.mX + aTarget.rect.mWidth / 2.0;
				const double aCandidateY = aTarget.rect.mY + aTarget.rect.mHeight / 2.0;
				const double aDx = aCandidateX - aCurrentX;
				const double aDy = aCandidateY - aCurrentY;
				double aPrimary = 0.0;
				double aPerpendicular = 0.0;
				switch (aDirection)
				{
					case 0: aPrimary = -aDy; aPerpendicular = std::abs(aDx); break;
					case 1: aPrimary = aDx; aPerpendicular = std::abs(aDy); break;
					case 2: aPrimary = aDy; aPerpendicular = std::abs(aDx); break;
					case 3: aPrimary = -aDx; aPerpendicular = std::abs(aDy); break;
					default: break;
				}
				if (aPrimary <= 0.0)
					continue;
				if (aPerpendicular > aPrimary * 1.1 + 48.0)
					continue;
				const bool anOverlap = (aDirection == 0 || aDirection == 2)
					? (aTarget.rect.mX < aCurrent->rect.mX + aCurrent->rect.mWidth
						&& aTarget.rect.mX + aTarget.rect.mWidth > aCurrent->rect.mX)
					: (aTarget.rect.mY < aCurrent->rect.mY + aCurrent->rect.mHeight
						&& aTarget.rect.mY + aTarget.rect.mHeight > aCurrent->rect.mY);
				const double aScore = aPrimary + aPerpendicular * (anOverlap ? 0.5 : 2.0);
				if (aBest == nullptr || aScore < aBestScore)
				{
					aBest = &aTarget;
					aBestScore = aScore;
				}
			}
			if (aBest != nullptr)
			{
				mGamepadFocusKind = aBest->kind;
				mGamepadSpot = aBest->spot;
			}
			aHighlightFocus();
			return;
		}
	}
	else
	{
		mGamepadDirection = -1;
	}

	if (aSouthPressed)
	{
		if (mGamepadFocusKind == 1)
		{
			ButtonPress(StoreScreen::StoreScreen_Back);
			ButtonDepress(StoreScreen::StoreScreen_Back);
			return;
		}
		if (mGamepadFocusKind == 2 || mGamepadFocusKind == 3)
		{
			const int aButtonId = mGamepadFocusKind == 2 ? StoreScreen::StoreScreen_Prev : StoreScreen::StoreScreen_Next;
			ButtonPress(aButtonId);
			ButtonDepress(aButtonId);
			mGamepadSpot = 0;
			mGamepadFocusKind = 0;
			for (int i = 0; i < MAX_PAGE_SPOTS; ++i)
			{
				const StoreItem aItemType = GetStoreItemType(i);
				if (aItemType != STORE_ITEM_INVALID && !IsItemUnavailable(aItemType))
				{
					mGamepadSpot = i;
					break;
				}
			}
			aHighlightFocus();
			return;
		}

		const StoreItem aItemType = GetStoreItemType(mGamepadSpot);
		if (aItemType != STORE_ITEM_INVALID && !IsItemUnavailable(aItemType))
		{
			aHighlightFocus();
			int aItemX, aItemY;
			GetStorePosition(mGamepadSpot, aItemX, aItemY);
			MouseDown(aItemX + 25, aItemY + 43, 1);
			// MouseDown() marks the pointer as the active source; this call
			// came from the gamepad, so keep the focused-item highlight.
			mGamepadFocusActive = true;
			aHighlightFocus();
		}
		return;
	}

	aHighlightFocus();
}
