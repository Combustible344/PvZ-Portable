#include "Plugin/PvzpLuaScriptHost.h"
#include "Plugin/PvzpImGuiHost.h"
#include "Plugin/PvzpLlmHttp.h"
#include "Plugin/PvzpLuaReflection.h"

#include "LawnApp.h"
#include "Lawn/Board.h"
#include "Lawn/Challenge.h"
#include "Lawn/Coin.h"
#include "Lawn/CursorObject.h"
#include "Lawn/GridItem.h"
#include "Lawn/LawnMower.h"
#include "Lawn/Plant.h"
#include "Lawn/Projectile.h"
#include "Lawn/SeedPacket.h"
#include "Lawn/System/PlayerInfo.h"
#include "Lawn/Widget/SeedChooserScreen.h"
#include "Lawn/Zombie.h"
#include "FileSystem.h"
#include "PvzpLib/PvzpLog.h"
#include "ProjectVersion.h"
#include "widget/Dialog.h"
#include "widget/DialogButton.h"

#include "lua.hpp"
#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <unordered_map>
#include <vector>

void LoadImGuiBindings(lua_State* theLua);
void LoadImDrawListBindings(lua_State* theLua);

namespace
{
	constexpr uint32_t kScriptTickIntervalMs = 100;
	constexpr uint64_t kScriptReloadCheckMs = 500;
	constexpr uint32_t kScriptInstructionStep = 100000;
	constexpr uint32_t kScriptInstructionBudget = 20 * 1000 * 1000;

	std::filesystem::path gScriptDirectory;

	struct ScriptInstance
	{
		std::string mName;
		std::filesystem::path mFolder;
		std::filesystem::path mEntryPath;
		std::filesystem::path mManifestPath;
		lua_State* mLua = nullptr;
		bool mError = false;
		bool mReloadRequested = false;
		bool mStampValid = false;
		std::filesystem::file_time_type mWriteTime{};
		uintmax_t mSize = 0;
		uint64_t mNextTickMs = 0;
		uint64_t mLastTickMs = 0;
	};

	std::vector<ScriptInstance> gScripts;
	ScriptInstance* gCallingScript = nullptr;
	struct EventSubscription
	{
		int64_t mId;
		std::string mName;
		int mFunctionRef;
	};
	std::unordered_map<lua_State*, std::vector<EventSubscription>> gEventSubscriptions;
	int64_t gNextEventSubscriptionId = 1;
	struct QueuedGameEvent
	{
		std::string mName;
		int mA;
		int mB;
		int mC;
		int mD;
	};
	std::deque<QueuedGameEvent> gEventQueue;
	constexpr size_t kMaxQueuedGameEvents = 1024;
	constexpr size_t kMaxEventSubscriptionsPerScript = 64;
	bool gReloadCheckScheduled = true;
	bool gShuttingDown = false;
	bool gVmEnabled = true;
	bool gScriptsUnloaded = false;
	uint64_t gNextReloadCheckMs = 0;
	uint32_t gInstructionBudget = 0;

	uint64_t NowMs()
	{
		using namespace std::chrono;
		return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
	}

	void LoadVmEnabledPreference()
	{
		const std::filesystem::path aPath = Sexy::PathFromU8(Sexy::GetAppDataPath("lua_vm.cfg"));
		std::ifstream aFile(aPath);
		if (!aFile)
			return;
		std::string aLine;
		if (!std::getline(aFile, aLine))
			return;
		if (aLine == "enabled=0" || aLine == "0" || aLine == "false")
			gVmEnabled = false;
		else if (aLine == "enabled=1" || aLine == "1" || aLine == "true")
			gVmEnabled = true;
	}

	void SaveVmEnabledPreference()
	{
		const std::filesystem::path aPath = Sexy::PathFromU8(Sexy::GetAppDataPath("lua_vm.cfg"));
		std::ofstream aFile(aPath, std::ios::binary | std::ios::trunc);
		if (!aFile)
		{
			PvzpLogLn("[lua] failed to save Lua VM preference");
			return;
		}
		aFile << (gVmEnabled ? "enabled=1\n" : "enabled=0\n");
	}

	LawnApp* GetApp()
	{
		return gLawnApp;
	}

	Board* GetBoard()
	{
		LawnApp* aApp = GetApp();
		return aApp != nullptr ? aApp->mBoard : nullptr;
	}

	Board* GetMutableBoard()
	{
		LawnApp* aApp = GetApp();
		if (aApp == nullptr || aApp->mGameScene != GameScenes::SCENE_PLAYING)
			return nullptr;
		Board* aBoard = aApp->mBoard;
		if (aBoard == nullptr || aBoard->mPaused || aBoard->mBoardFadeOutCounter >= 0 || aApp->GetDialogCount() > 0)
			return nullptr;
		return aBoard;
	}

	template <typename T>
	uint32_t CountLive(const T& theArray)
	{
		uint32_t aCount = 0;
		for (const auto* aItem : theArray)
		{
			if (!aItem->mDead)
				++aCount;
		}
		return aCount;
	}

	void LuaInstructionHook(lua_State* theLua, lua_Debug*)
	{
		if (gInstructionBudget <= kScriptInstructionStep)
		{
			gInstructionBudget = 0;
			luaL_error(theLua, "script instruction budget exceeded");
			return;
		}
		gInstructionBudget -= kScriptInstructionStep;
	}

	void ArmInstructionBudget()
	{
		gInstructionBudget = kScriptInstructionBudget;
	}

	void LogLuaError(const char* theWhere, const char* theMessage)
	{
		PvzpLogLn("[lua] {}: {}", theWhere, theMessage != nullptr ? theMessage : "(unknown error)");
	}

	void SetLuaError(const char* theWhere, lua_State* theLua)
	{
		const char* aMessage = lua_tostring(theLua, -1);
		LogLuaError(theWhere, aMessage != nullptr ? aMessage : "(non-string error)");
		lua_pop(theLua, 1);
	}

	bool CallLuaFunction(lua_State* theLua, const char* theName, bool theRequired,
		const bool theHasArgument = false, double theArgument = 0.0)
	{
		lua_getglobal(theLua, theName);
		if (!lua_isfunction(theLua, -1))
		{
			lua_pop(theLua, 1);
			if (theRequired)
				PvzpLogLn("[lua] missing function {}", theName);
			return !theRequired;
		}

		int aArgCount = 0;
		if (theHasArgument)
		{
			lua_pushnumber(theLua, theArgument);
			aArgCount = 1;
		}

		ArmInstructionBudget();
		const int aResult = lua_pcall(theLua, aArgCount, 0, 0);
		if (aResult != LUA_OK)
		{
			SetLuaError(theName, theLua);
			return false;
		}
		return true;
	}

	void SetTableInteger(lua_State* theLua, const char* theName, lua_Integer theValue)
	{
		lua_pushinteger(theLua, theValue);
		lua_setfield(theLua, -2, theName);
	}

	void SetTableBool(lua_State* theLua, const char* theName, bool theValue)
	{
		lua_pushboolean(theLua, theValue ? 1 : 0);
		lua_setfield(theLua, -2, theName);
	}

	void SetTableNumber(lua_State* theLua, const char* theName, double theValue)
	{
		lua_pushnumber(theLua, theValue);
		lua_setfield(theLua, -2, theName);
	}

	void SetTableString(lua_State* theLua, const char* theName, const std::string& theValue)
	{
		lua_pushlstring(theLua, theValue.data(), theValue.size());
		lua_setfield(theLua, -2, theName);
	}

	int PushResult(lua_State* theLua, const char* theError)
	{
		if (theError == nullptr)
		{
			lua_pushboolean(theLua, 1);
			return 1;
		}
		lua_pushboolean(theLua, 0);
		lua_pushstring(theLua, theError);
		return 2;
	}

	int LuaLog(lua_State* theLua)
	{
		const int aCount = lua_gettop(theLua);
		std::string aLine;
		for (int i = 1; i <= aCount; ++i)
		{
			size_t aLength = 0;
			const char* aPart = luaL_tolstring(theLua, i, &aLength);
			if (!aLine.empty())
				aLine += ' ';
			if (aPart != nullptr)
				aLine.append(aPart, aLength);
			lua_pop(theLua, 1);
		}
		PvzpLogLn("[lua] {}", aLine);
		return 0;
	}

	int LuaUiInputText(lua_State* theLua)
	{
		const char* aLabel = luaL_checkstring(theLua, 1);
		size_t aLength = 0;
		const char* aValue = luaL_optlstring(theLua, 2, "", &aLength);
		const lua_Number aWidth = luaL_optnumber(theLua, 3, 0.0);
		if (aLabel == nullptr || aLabel[0] == '\0')
			aLabel = "##pvz_ui_input";
		constexpr size_t kMaxBufferBytes = 1024 * 1024;
		const size_t aBufferSize = std::min(kMaxBufferBytes,
			std::max<size_t>(4096, aLength + 1024));
		std::vector<char> aBuffer(aBufferSize, '\0');
		const size_t aCopyLength = std::min(aLength, aBufferSize - 1);
		std::memcpy(aBuffer.data(), aValue != nullptr ? aValue : "", aCopyLength);
		if (aWidth > 0.0)
			ImGui::PushItemWidth(static_cast<float>(aWidth));
		const bool aChanged = ImGui::InputText(aLabel, aBuffer.data(), aBuffer.size());
		if (aWidth > 0.0)
			ImGui::PopItemWidth();
		lua_pushstring(theLua, aBuffer.data());
		lua_pushboolean(theLua, aChanged ? 1 : 0);
		return 2;
	}

	int LuaUiInputTextMultiline(lua_State* theLua)
	{
		const char* aLabel = luaL_checkstring(theLua, 1);
		size_t aLength = 0;
		const char* aValue = luaL_optlstring(theLua, 2, "", &aLength);
		const lua_Number aWidth = luaL_optnumber(theLua, 3, 0.0);
		const lua_Number aHeight = luaL_optnumber(theLua, 4, 80.0);
		if (aLabel == nullptr || aLabel[0] == '\0')
			aLabel = "##pvz_ui_input_multiline";
		constexpr size_t kMaxBufferBytes = 1024 * 1024;
		const size_t aBufferSize = std::min(kMaxBufferBytes,
			std::max<size_t>(8192, aLength + 4096));
		std::vector<char> aBuffer(aBufferSize, '\0');
		const size_t aCopyLength = std::min(aLength, aBufferSize - 1);
		std::memcpy(aBuffer.data(), aValue != nullptr ? aValue : "", aCopyLength);
		const float aWidgetWidth = aWidth > 0.0
			? static_cast<float>(aWidth) : ImGui::GetContentRegionAvail().x;
		const float aWidgetHeight = aHeight > 0.0 ? static_cast<float>(aHeight) : 80.0f;
		const bool aChanged = ImGui::InputTextMultiline(aLabel, aBuffer.data(), aBuffer.size(),
			ImVec2(aWidgetWidth, aWidgetHeight));
		lua_pushstring(theLua, aBuffer.data());
		lua_pushboolean(theLua, aChanged ? 1 : 0);
		return 2;
	}

	int LuaGetVersion(lua_State* theLua)
	{
		lua_pushstring(theLua, PVZP_VERSION);
		return 1;
	}

	int LuaGetApp(lua_State* theLua)
	{
		LawnApp* aApp = GetApp();
		if (aApp == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		lua_createtable(theLua, 0, 10);
		SetTableInteger(theLua, "game_scene", static_cast<lua_Integer>(aApp->mGameScene));
		SetTableInteger(theLua, "game_mode", static_cast<lua_Integer>(aApp->mGameMode));
		SetTableBool(theLua, "board_available", aApp->mBoard != nullptr);
		const bool aChoosingSeeds = aApp->mSeedChooserScreen != nullptr
			&& aApp->mSeedChooserScreen->mMouseVisible;
		const int aDialogCount = aApp->GetDialogCount();
		SetTableBool(theLua, "choosing_seeds", aChoosingSeeds);
		SetTableInteger(theLua, "dialog_count", aDialogCount);
		const char* aPhase = "other";
		if (aDialogCount > 0)
			aPhase = "dialog";
		else if (aChoosingSeeds)
			aPhase = "chooser";
		else if (aApp->mGameScene == GameScenes::SCENE_PLAYING && aApp->mBoard != nullptr)
			aPhase = aApp->mBoard->mLevelComplete ? "ended" : "playing";
		lua_pushstring(theLua, aPhase);
		lua_setfield(theLua, -2, "phase");
		SetTableInteger(theLua, "app_counter", static_cast<lua_Integer>(aApp->mAppCounter));
		return 1;
	}

	int LuaGetBoard(lua_State* theLua)
	{
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		lua_createtable(theLua, 0, 24);
		SetTableInteger(theLua, "board_handle", static_cast<lua_Integer>(reinterpret_cast<uintptr_t>(aBoard)));
		SetTableInteger(theLua, "level", aBoard->mLevel);
		SetTableInteger(theLua, "background", static_cast<lua_Integer>(aBoard->mBackground));
		SetTableInteger(theLua, "sun", aBoard->mSunMoney);
		SetTableInteger(theLua, "current_wave", aBoard->mCurrentWave);
		SetTableInteger(theLua, "num_waves", aBoard->mNumWaves);
		SetTableInteger(theLua, "total_spawned_waves", aBoard->mTotalSpawnedWaves);
		SetTableInteger(theLua, "survival_stage", aBoard->mChallenge != nullptr ? aBoard->mChallenge->mSurvivalStage : 0);
		SetTableInteger(theLua, "main_counter", static_cast<lua_Integer>(aBoard->mMainCounter));
		SetTableInteger(theLua, "update_counter", static_cast<lua_Integer>(aBoard->mBoardUpdateCounter));
		SetTableBool(theLua, "paused", aBoard->mPaused);
		SetTableBool(theLua, "level_complete", aBoard->mLevelComplete);
		SetTableInteger(theLua, "board_fade_out_counter", aBoard->mBoardFadeOutCounter);
		SetTableInteger(theLua, "plant_count", static_cast<lua_Integer>(CountLive(aBoard->mPlants)));
		SetTableInteger(theLua, "zombie_count", static_cast<lua_Integer>(CountLive(aBoard->mZombies)));
		SetTableInteger(theLua, "projectile_count", static_cast<lua_Integer>(CountLive(aBoard->mProjectiles)));
		SetTableInteger(theLua, "coin_count", static_cast<lua_Integer>(CountLive(aBoard->mCoins)));
		SetTableInteger(theLua, "grid_item_count", static_cast<lua_Integer>(CountLive(aBoard->mGridItems)));
		SetTableInteger(theLua, "row_count", aBoard->StageHas6Rows() ? 6 : 5);
		SetTableBool(theLua, "is_night", aBoard->StageIsNight());
		SetTableBool(theLua, "has_pool", aBoard->StageHasPool());
		SetTableBool(theLua, "has_fog", aBoard->StageHasFog());
		SetTableBool(theLua, "has_roof", aBoard->StageHasRoof());
		SetTableBool(theLua, "has_gravestones", aBoard->StageHasGraveStones());
		SetTableBool(theLua, "has_conveyor", aBoard->HasConveyorBeltSeedBank());
		SetTableBool(theLua, "has_progress_meter", aBoard->HasProgressMeter());
		SetTableBool(theLua, "is_final_survival_stage", aBoard->IsFinalSurvivalStage());
		SetTableBool(theLua, "final_boss_killed", aBoard->mFinalBossKilled);
		SetTableBool(theLua, "award_spawned", aBoard->mLevelAwardSpawned);
		SetTableInteger(theLua, "sun_countdown", aBoard->mSunCountDown);
		SetTableInteger(theLua, "suns_fallen", aBoard->mNumSunsFallen);
		SetTableInteger(theLua, "zombie_countdown", aBoard->mZombieCountDown);
		SetTableInteger(theLua, "huge_wave_countdown", aBoard->mHugeWaveCountDown);
		SetTableInteger(theLua, "zombie_health_to_next_wave", aBoard->mZombieHealthToNextWave);
		SetTableInteger(theLua, "tutorial_state", static_cast<lua_Integer>(aBoard->mTutorialState));
		SetTableInteger(theLua, "time_stop_counter", aBoard->mTimeStopCounter);
		SetTableInteger(theLua, "ice_trap_counter", aBoard->mIceTrapCounter);
		SetTableInteger(theLua, "zombies_on_screen", aBoard->CountZombiesOnScreen());
		SetTableInteger(theLua, "gargantuar_count", aBoard->GetLiveGargantuarCount());
		SetTableInteger(theLua, "untriggered_mowers", aBoard->CountUntriggerLawnMowers());
		SetTableInteger(theLua, "survival_flags_completed", aBoard->GetSurvivalFlagsCompleted());
		SetTableInteger(theLua, "coins_collected", static_cast<lua_Integer>(aBoard->mCoinsCollected));
		SetTableInteger(theLua, "level_coins_collected", static_cast<lua_Integer>(aBoard->mLevelCoinsCollected));
		SetTableInteger(theLua, "plants_eaten", static_cast<lua_Integer>(aBoard->mPlantsEaten));
		SetTableInteger(theLua, "plants_shoveled", static_cast<lua_Integer>(aBoard->mPlantsShoveled));
		SetTableInteger(theLua, "graves_cleared", static_cast<lua_Integer>(aBoard->mGravesCleared));
		if (aBoard->mChallenge != nullptr)
		{
			Challenge* aChallenge = aBoard->mChallenge.get();
			lua_createtable(theLua, 0, 10);
			SetTableInteger(theLua, "state", static_cast<lua_Integer>(aChallenge->mChallengeState));
			SetTableInteger(theLua, "state_counter", aChallenge->mChallengeStateCounter);
			SetTableInteger(theLua, "survival_stage", aChallenge->mSurvivalStage);
			SetTableInteger(theLua, "conveyor_belt_counter", aChallenge->mConveyorBeltCounter);
			SetTableInteger(theLua, "score", aChallenge->mChallengeScore);
			SetTableInteger(theLua, "grid_x", aChallenge->mChallengeGridX);
			SetTableInteger(theLua, "grid_y", aChallenge->mChallengeGridY);
			SetTableInteger(theLua, "scary_potter_pots", aChallenge->mScaryPotterPots);
			SetTableInteger(theLua, "rain_counter", aChallenge->mRainCounter);
			SetTableInteger(theLua, "tree_talk_index", aChallenge->mTreeOfWisdomTalkIndex);
			SetTableInteger(theLua, "tree_size",
				aBoard->mApp->mGameMode == GameMode::GAMEMODE_TREE_OF_WISDOM
					? aChallenge->TreeOfWisdomGetSize() : 0);
			SetTableBool(theLua, "tree_mode",
				aBoard->mApp->mGameMode == GameMode::GAMEMODE_TREE_OF_WISDOM);
			SetTableBool(theLua, "tree_speaking",
				aChallenge->mChallengeState == STATECHALLENGE_TREE_GIVE_WISDOM
				|| aChallenge->mChallengeState == STATECHALLENGE_TREE_BABBLING);
			lua_setfield(theLua, -2, "challenge");
		}
		return 1;
	}

	int LuaGetPlayer(lua_State* theLua)
	{
		LawnApp* aApp = GetApp();
		PlayerInfo* aPlayer = aApp != nullptr ? aApp->mPlayerInfo : nullptr;
		if (aPlayer == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		lua_createtable(theLua, 0, 12);
		SetTableString(theLua, "name", aPlayer->mName);
		SetTableInteger(theLua, "id", static_cast<lua_Integer>(aPlayer->mId));
		SetTableInteger(theLua, "coins", aPlayer->mCoins);
		SetTableInteger(theLua, "level", aPlayer->mLevel);
		SetTableInteger(theLua, "finished_adventure", static_cast<lua_Integer>(aPlayer->mFinishedAdventure));
		SetTableInteger(theLua, "play_time_active", static_cast<lua_Integer>(aPlayer->mPlayTimeActivePlayer));
		SetTableInteger(theLua, "play_time_inactive", static_cast<lua_Integer>(aPlayer->mPlayTimeInactivePlayer));
		SetTableInteger(theLua, "num_potted_plants", aPlayer->mNumPottedPlants > 0 ? aPlayer->mNumPottedPlants : 0);
		SetTableBool(theLua, "has_unlocked_minigames", aPlayer->mHasUnlockedMinigames != 0);
		SetTableBool(theLua, "has_unlocked_puzzle_mode", aPlayer->mHasUnlockedPuzzleMode != 0);
		SetTableBool(theLua, "has_unlocked_survival_mode", aPlayer->mHasUnlockedSurvivalMode != 0);
		SetTableBool(theLua, "has_new_minigame", aPlayer->mHasNewMiniGame != 0);
		SetTableBool(theLua, "has_new_scary_potter", aPlayer->mHasNewScaryPotter != 0);
		SetTableBool(theLua, "has_new_izombie", aPlayer->mHasNewIZombie != 0);
		SetTableBool(theLua, "has_new_survival", aPlayer->mHasNewSurvival != 0);
		return 1;
	}

	int LuaListScripts(lua_State* theLua)
	{
		lua_createtable(theLua, static_cast<int>(gScripts.size()), 0);
		lua_Integer anIndex = 0;
		for (const ScriptInstance& aScript : gScripts)
		{
			const bool aActive = aScript.mLua != nullptr;
			bool aHasTick = false;
			bool aHasImGui = false;
			bool aHasLayout = false;
			if (aScript.mLua != nullptr)
			{
				for (const auto& [aName, aResult] : std::initializer_list<std::pair<const char*, bool*>>{
					{ "on_tick", &aHasTick }, { "on_imgui", &aHasImGui }, { "ui_layout", &aHasLayout } })
				{
					lua_getglobal(aScript.mLua, aName);
					*aResult = lua_isfunction(aScript.mLua, -1);
					lua_pop(aScript.mLua, 1);
				}
			}

			lua_createtable(theLua, 0, 8);
			const std::string aName = aScript.mName;
			const std::string aFolder = Sexy::PathToU8(aScript.mFolder.filename());
			lua_pushlstring(theLua, aName.data(), aName.size());
			lua_setfield(theLua, -2, "name");
			lua_pushlstring(theLua, aFolder.data(), aFolder.size());
			lua_setfield(theLua, -2, "folder");
			SetTableInteger(theLua, "size", static_cast<lua_Integer>(aScript.mSize));
			SetTableBool(theLua, "active", aActive);
			SetTableBool(theLua, "has_tick", aHasTick);
			SetTableBool(theLua, "has_imgui", aHasImGui);
			SetTableBool(theLua, "has_layout", aHasLayout);
			SetTableBool(theLua, "error", aScript.mError);
			lua_rawseti(theLua, -2, ++anIndex);
		}
		return 1;
	}

	int LuaGetSeedPacketCount(lua_State* theLua)
	{
		Board* aBoard = GetBoard();
		lua_pushinteger(theLua, aBoard != nullptr && aBoard->mSeedBank != nullptr
			? static_cast<lua_Integer>(aBoard->mSeedBank->mNumPackets) : 0);
		return 1;
	}

	int LuaGetSeedPacket(lua_State* theLua)
	{
		const lua_Integer aSlot = luaL_checkinteger(theLua, 1);
		Board* aBoard = GetBoard();
		if (aBoard == nullptr || aBoard->mSeedBank == nullptr || aSlot < 0
			|| aSlot >= static_cast<lua_Integer>(aBoard->mSeedBank->mNumPackets))
		{
			lua_pushnil(theLua);
			return 1;
		}

		SeedPacket& aPacket = aBoard->mSeedBank->mSeedPackets[aSlot];
		lua_createtable(theLua, 0, 16);
		SetTableInteger(theLua, "slot", static_cast<lua_Integer>(aSlot));
		SetTableInteger(theLua, "seed_type", static_cast<lua_Integer>(aPacket.mPacketType));
		SetTableInteger(theLua, "imitater_type", static_cast<lua_Integer>(aPacket.mImitaterType));
		SetTableInteger(theLua, "cost", aPacket.mPacketType == SeedType::SEED_NONE
			? 0 : aBoard->GetCurrentPlantCost(aPacket.mPacketType, aPacket.mImitaterType));
		SetTableInteger(theLua, "refresh_counter", aPacket.mRefreshCounter);
		SetTableInteger(theLua, "refresh_time", aPacket.mRefreshTime);
		SetTableBool(theLua, "active", aPacket.mActive);
		SetTableBool(theLua, "can_pickup", aPacket.CanPickUp());
		return 1;
	}

	int LuaGetPlants(lua_State* theLua)
	{
		lua_createtable(theLua, 0, 0);
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
			return 1;
		for (Plant* aPlant : aBoard->mPlants)
		{
			if (aPlant->mDead)
				continue;
			lua_createtable(theLua, 0, 18);
			SetTableInteger(theLua, "id", static_cast<lua_Integer>(aBoard->mPlants.DataArrayGetID(aPlant)));
			SetTableInteger(theLua, "seed_type", static_cast<lua_Integer>(aPlant->mSeedType));
			SetTableInteger(theLua, "imitater_type", static_cast<lua_Integer>(aPlant->mImitaterType));
			SetTableInteger(theLua, "col", aPlant->mPlantCol);
			SetTableInteger(theLua, "row", aPlant->mRow);
			SetTableInteger(theLua, "x", aPlant->mX);
			SetTableInteger(theLua, "y", aPlant->mY);
			SetTableInteger(theLua, "health", aPlant->mPlantHealth);
			SetTableInteger(theLua, "max_health", aPlant->mPlantMaxHealth);
			SetTableInteger(theLua, "state", static_cast<lua_Integer>(aPlant->mState));
			SetTableInteger(theLua, "state_countdown", aPlant->mStateCountdown);
			SetTableInteger(theLua, "subclass", aPlant->mSubclass);
			SetTableInteger(theLua, "target_x", aPlant->mTargetX);
			SetTableInteger(theLua, "target_y", aPlant->mTargetY);
			SetTableInteger(theLua, "start_row", aPlant->mStartRow);
			SetTableInteger(theLua, "launch_counter", aPlant->mLaunchCounter);
			SetTableInteger(theLua, "launch_rate", aPlant->mLaunchRate);
			SetTableInteger(theLua, "shooting_counter", aPlant->mShootingCounter);
			SetTableInteger(theLua, "disappear_countdown", aPlant->mDisappearCountdown);
			SetTableInteger(theLua, "do_special_countdown", aPlant->mDoSpecialCountdown);
			SetTableInteger(theLua, "blink_countdown", aPlant->mBlinkCountdown);
			SetTableInteger(theLua, "recently_eaten_countdown", aPlant->mRecentlyEatenCountdown);
			SetTableInteger(theLua, "wake_up_counter", aPlant->mWakeUpCounter);
			SetTableInteger(theLua, "target_zombie_id", static_cast<lua_Integer>(aPlant->mTargetZombieID));
			SetTableInteger(theLua, "on_bungee_state", static_cast<lua_Integer>(aPlant->mOnBungeeState));
			SetTableBool(theLua, "asleep", aPlant->mIsAsleep);
			SetTableBool(theLua, "on_board", aPlant->mIsOnBoard);
			SetTableBool(theLua, "squished", aPlant->mSquished);
			lua_rawseti(theLua, 1, lua_rawlen(theLua, 1));
		}
		return 1;
	}

	int LuaGetTerrain(lua_State* theLua)
	{
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		lua_createtable(theLua, MAX_GRID_SIZE_Y, 0);
		for (int aRow = 0; aRow < MAX_GRID_SIZE_Y; ++aRow)
		{
			lua_createtable(theLua, MAX_GRID_SIZE_X, 0);
			for (int aCol = 0; aCol < MAX_GRID_SIZE_X; ++aCol)
			{
				lua_pushinteger(theLua, static_cast<lua_Integer>(aBoard->mGridSquareType[aCol][aRow]));
				lua_rawseti(theLua, -2, aCol + 1);
			}
			lua_rawseti(theLua, -2, aRow + 1);
		}
		return 1;
	}

	int LuaGetZombies(lua_State* theLua)
	{
		lua_createtable(theLua, 0, 0);
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
			return 1;
		for (Zombie* aZombie : aBoard->mZombies)
		{
			if (aZombie->mDead)
				continue;
			lua_createtable(theLua, 0, 16);
			SetTableInteger(theLua, "id", static_cast<lua_Integer>(aBoard->mZombies.DataArrayGetID(aZombie)));
			SetTableInteger(theLua, "zombie_type", static_cast<lua_Integer>(aZombie->mZombieType));
			SetTableInteger(theLua, "row", aZombie->mRow);
			lua_pushnumber(theLua, aZombie->mPosX);
			lua_setfield(theLua, -2, "x");
			lua_pushnumber(theLua, aZombie->mPosY);
			lua_setfield(theLua, -2, "y");
			SetTableInteger(theLua, "body_health", aZombie->mBodyHealth);
			SetTableInteger(theLua, "helm_health", aZombie->mHelmHealth);
			SetTableInteger(theLua, "shield_health", aZombie->mShieldHealth);
			SetTableInteger(theLua, "phase", static_cast<lua_Integer>(aZombie->mZombiePhase));
			SetTableInteger(theLua, "zombie_age", aZombie->mZombieAge);
			SetTableInteger(theLua, "body_max_health", aZombie->mBodyMaxHealth);
			SetTableInteger(theLua, "helm_health_max", aZombie->mHelmMaxHealth);
			SetTableInteger(theLua, "shield_health_max", aZombie->mShieldMaxHealth);
			SetTableInteger(theLua, "helm_type", static_cast<lua_Integer>(aZombie->mHelmType));
			SetTableInteger(theLua, "shield_type", static_cast<lua_Integer>(aZombie->mShieldType));
			SetTableInteger(theLua, "flying_health", aZombie->mFlyingHealth);
			SetTableInteger(theLua, "flying_max_health", aZombie->mFlyingMaxHealth);
			SetTableInteger(theLua, "from_wave", aZombie->mFromWave);
			SetTableInteger(theLua, "phase_counter", aZombie->mPhaseCounter);
			SetTableInteger(theLua, "zombie_height", static_cast<lua_Integer>(aZombie->mZombieHeight));
			SetTableInteger(theLua, "chilled_counter", aZombie->mChilledCounter);
			SetTableInteger(theLua, "buttered_counter", aZombie->mButteredCounter);
			SetTableInteger(theLua, "ice_trap_counter", aZombie->mIceTrapCounter);
			SetTableInteger(theLua, "target_plant_id", static_cast<lua_Integer>(aZombie->mTargetPlantID));
			SetTableInteger(theLua, "target_row", aZombie->mTargetRow);
			SetTableInteger(theLua, "target_col", aZombie->mTargetCol);
			SetTableInteger(theLua, "use_ladder_col", aZombie->mUseLadderCol);
			SetTableBool(theLua, "is_eating", aZombie->mIsEating);
			SetTableBool(theLua, "has_head", aZombie->mHasHead);
			SetTableBool(theLua, "has_arm", aZombie->mHasArm);
			SetTableBool(theLua, "has_object", aZombie->mHasObject);
			SetTableBool(theLua, "in_pool", aZombie->mInPool);
			SetTableBool(theLua, "on_high_ground", aZombie->mOnHighGround);
			SetTableBool(theLua, "mind_controlled", aZombie->mMindControlled);
			SetTableNumber(theLua, "vel_x", aZombie->mVelX);
			SetTableNumber(theLua, "altitude", aZombie->mAltitude);
			SetTableNumber(theLua, "scale", aZombie->mScaleZombie);
			lua_rawseti(theLua, 1, lua_rawlen(theLua, 1));
		}
		return 1;
	}

	int LuaGetGridItems(lua_State* theLua)
	{
		lua_createtable(theLua, 0, 0);
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
			return 1;
		for (GridItem* aItem : aBoard->mGridItems)
		{
			if (aItem->mDead)
				continue;
			lua_createtable(theLua, 0, 16);
			SetTableInteger(theLua, "id", static_cast<lua_Integer>(aBoard->mGridItems.DataArrayGetID(aItem)));
			SetTableInteger(theLua, "type", static_cast<lua_Integer>(aItem->mGridItemType));
			SetTableInteger(theLua, "state", static_cast<lua_Integer>(aItem->mGridItemState));
			SetTableInteger(theLua, "col", aItem->mGridX);
			SetTableInteger(theLua, "row", aItem->mGridY);
			SetTableInteger(theLua, "counter", aItem->mGridItemCounter);
			SetTableInteger(theLua, "sun_count", aItem->mSunCount);
			SetTableInteger(theLua, "seed_type", static_cast<lua_Integer>(aItem->mSeedType));
			SetTableInteger(theLua, "zombie_type", static_cast<lua_Integer>(aItem->mZombieType));
			SetTableInteger(theLua, "scary_pot_type", static_cast<lua_Integer>(aItem->mScaryPotType));
			SetTableInteger(theLua, "transparent_counter", aItem->mTransparentCounter);
			SetTableBool(theLua, "highlighted", aItem->mHighlighted);
			SetTableNumber(theLua, "x", aItem->mPosX);
			SetTableNumber(theLua, "y", aItem->mPosY);
			lua_rawseti(theLua, 1, lua_rawlen(theLua, 1));
		}
		return 1;
	}

	int LuaGetLawnMowers(lua_State* theLua)
	{
		lua_createtable(theLua, 0, 0);
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
			return 1;
		for (LawnMower* aMower : aBoard->mLawnMowers)
		{
			if (aMower->mDead)
				continue;
			lua_createtable(theLua, 0, 12);
			SetTableInteger(theLua, "id", static_cast<lua_Integer>(aBoard->mLawnMowers.DataArrayGetID(aMower)));
			SetTableInteger(theLua, "row", aMower->mRow);
			SetTableInteger(theLua, "state", static_cast<lua_Integer>(aMower->mMowerState));
			SetTableInteger(theLua, "type", static_cast<lua_Integer>(aMower->mMowerType));
			SetTableInteger(theLua, "height", static_cast<lua_Integer>(aMower->mMowerHeight));
			SetTableInteger(theLua, "chomp_counter", aMower->mChompCounter);
			SetTableInteger(theLua, "rolling_in_counter", aMower->mRollingInCounter);
			SetTableBool(theLua, "visible", aMower->mVisible);
			SetTableNumber(theLua, "x", aMower->mPosX);
			SetTableNumber(theLua, "y", aMower->mPosY);
			SetTableNumber(theLua, "altitude", aMower->mAltitude);
			lua_rawseti(theLua, 1, lua_rawlen(theLua, 1));
		}
		return 1;
	}

	int LuaGetProjectiles(lua_State* theLua)
	{
		lua_createtable(theLua, 0, 0);
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
			return 1;
		for (Projectile* aProjectile : aBoard->mProjectiles)
		{
			if (aProjectile->mDead)
				continue;
			lua_createtable(theLua, 0, 16);
			SetTableInteger(theLua, "id", static_cast<lua_Integer>(aBoard->mProjectiles.DataArrayGetID(aProjectile)));
			SetTableInteger(theLua, "type", static_cast<lua_Integer>(aProjectile->mProjectileType));
			SetTableInteger(theLua, "row", aProjectile->mRow);
			SetTableInteger(theLua, "motion_type", static_cast<lua_Integer>(aProjectile->mMotionType));
			SetTableInteger(theLua, "age", aProjectile->mProjectileAge);
			SetTableInteger(theLua, "damage", aProjectile->GetProjectileDef().mDamage);
			SetTableInteger(theLua, "target_zombie_id", static_cast<lua_Integer>(aProjectile->mTargetZombieID));
			SetTableInteger(theLua, "cob_target_row", aProjectile->mCobTargetRow);
			SetTableNumber(theLua, "x", aProjectile->mPosX);
			SetTableNumber(theLua, "y", aProjectile->mPosY);
			SetTableNumber(theLua, "z", aProjectile->mPosZ);
			SetTableNumber(theLua, "vel_x", aProjectile->mVelX);
			SetTableNumber(theLua, "vel_y", aProjectile->mVelY);
			SetTableNumber(theLua, "vel_z", aProjectile->mVelZ);
			SetTableBool(theLua, "on_high_ground", aProjectile->mOnHighGround);
			lua_rawseti(theLua, 1, lua_rawlen(theLua, 1));
		}
		return 1;
	}

	int LuaGetCoins(lua_State* theLua)
	{
		lua_createtable(theLua, 0, 0);
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
			return 1;
		for (Coin* aCoin : aBoard->mCoins)
		{
			if (aCoin->mDead)
				continue;
			lua_createtable(theLua, 0, 16);
			SetTableInteger(theLua, "id", static_cast<lua_Integer>(aBoard->mCoins.DataArrayGetID(aCoin)));
			SetTableInteger(theLua, "type", static_cast<lua_Integer>(aCoin->mType));
			SetTableInteger(theLua, "motion", static_cast<lua_Integer>(aCoin->mCoinMotion));
			SetTableInteger(theLua, "age", aCoin->mCoinAge);
			SetTableInteger(theLua, "value", aCoin->GetSunValue());
			SetTableInteger(theLua, "usable_seed_type", static_cast<lua_Integer>(aCoin->mUsableSeedType));
			SetTableBool(theLua, "being_collected", aCoin->mIsBeingCollected);
			SetTableBool(theLua, "needs_bouncy_arrow", aCoin->mNeedsBouncyArrow);
			SetTableBool(theLua, "has_bouncy_arrow", aCoin->mHasBouncyArrow);
			SetTableBool(theLua, "hit_ground", aCoin->mHitGround);
			SetTableNumber(theLua, "x", aCoin->mPosX);
			SetTableNumber(theLua, "y", aCoin->mPosY);
			SetTableNumber(theLua, "vel_x", aCoin->mVelX);
			SetTableNumber(theLua, "vel_y", aCoin->mVelY);
			lua_rawseti(theLua, 1, lua_rawlen(theLua, 1));
		}
		return 1;
	}

	int LuaGetDialogs(lua_State* theLua)
	{
		lua_createtable(theLua, 0, 0);
		LawnApp* aApp = GetApp();
		if (aApp == nullptr)
			return 1;
		lua_Integer anIndex = 0;
		for (Dialog* aDialog : aApp->mDialogList)
		{
			if (aDialog == nullptr)
				continue;
			lua_createtable(theLua, 0, 12);
			SetTableInteger(theLua, "index", ++anIndex - 1);
			SetTableInteger(theLua, "id", aDialog->mId);
			SetTableInteger(theLua, "button_mode", aDialog->mButtonMode);
			SetTableInteger(theLua, "result", aDialog->mResult);
			SetTableBool(theLua, "is_modal", aDialog->mIsModal);
			SetTableString(theLua, "header", aDialog->mDialogHeader);
			SetTableString(theLua, "lines", aDialog->mDialogLines);
			SetTableString(theLua, "footer", aDialog->mDialogFooter);
			lua_createtable(theLua, 0, 2);
			DialogButton* aButtons[2] = { aDialog->mYesButton.get(), aDialog->mNoButton.get() };
			for (DialogButton* aButton : aButtons)
			{
				if (aButton == nullptr || !aButton->mVisible)
					continue;
				lua_createtable(theLua, 0, 4);
				SetTableInteger(theLua, "id", aButton->mId);
				SetTableString(theLua, "label", aButton->mLabel);
				lua_rawseti(theLua, -2, lua_rawlen(theLua, -2) + 1);
			}
			lua_setfield(theLua, -2, "buttons");
			lua_rawseti(theLua, -2, anIndex);
		}
		return 1;
	}

	int LuaPressDialogButton(lua_State* theLua)
	{
		const lua_Integer anIndex = luaL_checkinteger(theLua, 1);
		LawnApp* aApp = GetApp();
		if (aApp == nullptr)
			return PushResult(theLua, "not ready");
		if (anIndex < 0 || anIndex >= static_cast<lua_Integer>(aApp->mDialogList.size()))
			return PushResult(theLua, "invalid dialog index");
		auto aDialogIt = aApp->mDialogList.begin();
		std::advance(aDialogIt, static_cast<std::ptrdiff_t>(anIndex));
		Dialog* aDialog = *aDialogIt;
		if (aDialog == nullptr)
			return PushResult(theLua, "invalid dialog");
		int aButtonId = 0;
		if (lua_isnoneornil(theLua, 2))
		{
			if (aDialog->mYesButton != nullptr && aDialog->mYesButton->mVisible)
				aButtonId = aDialog->mYesButton->mId;
			else if (aDialog->mNoButton != nullptr && aDialog->mNoButton->mVisible)
				aButtonId = aDialog->mNoButton->mId;
			else
				return PushResult(theLua, "no visible dialog button");
		}
		else
		{
			aButtonId = static_cast<int>(luaL_checkinteger(theLua, 2));
			const bool aYes = aDialog->mYesButton != nullptr && aDialog->mYesButton->mVisible
				&& aDialog->mYesButton->mId == aButtonId;
			const bool aNo = aDialog->mNoButton != nullptr && aDialog->mNoButton->mVisible
				&& aDialog->mNoButton->mId == aButtonId;
			if (!aYes && !aNo)
				return PushResult(theLua, "invalid dialog button");
		}
		aDialog->ButtonDepress(aButtonId);
		return PushResult(theLua, nullptr);
	}

	int LuaSetTreeWisdomText(lua_State* theLua)
	{
		Board* aBoard = GetBoard();
		Challenge* aChallenge = aBoard != nullptr ? aBoard->mChallenge.get() : nullptr;
		if (aChallenge == nullptr)
			return PushResult(theLua, "no challenge");
		if (lua_isnoneornil(theLua, 1))
		{
			aChallenge->mTreeOfWisdomOverrideText.clear();
			return PushResult(theLua, nullptr);
		}
		size_t aLength = 0;
		const char* aText = luaL_checklstring(theLua, 1, &aLength);
		if (aLength > 1024)
			return PushResult(theLua, "wisdom text too long");
		aChallenge->mTreeOfWisdomOverrideText.assign(aText, aLength);
		return PushResult(theLua, nullptr);
	}

	int LuaSetTreeWisdomHold(lua_State* theLua)
	{
		Board* aBoard = GetBoard();
		Challenge* aChallenge = aBoard != nullptr ? aBoard->mChallenge.get() : nullptr;
		if (aChallenge == nullptr)
			return PushResult(theLua, "no challenge");
		aChallenge->mTreeOfWisdomHoldSpeech = lua_toboolean(theLua, 1) != 0;
		return PushResult(theLua, nullptr);
	}

	int LuaCanPlant(lua_State* theLua)
	{
		const lua_Integer aSeedType = luaL_checkinteger(theLua, 1);
		const lua_Integer aCol = luaL_checkinteger(theLua, 2);
		const lua_Integer aRow = luaL_checkinteger(theLua, 3);
		if (aSeedType < 0 || aSeedType >= static_cast<lua_Integer>(NUM_SEED_TYPES)
			|| aCol < 0 || aCol >= MAX_GRID_SIZE_X || aRow < 0 || aRow >= MAX_GRID_SIZE_Y)
			return PushResult(theLua, "invalid argument");
		Board* aBoard = GetMutableBoard();
		if (aBoard == nullptr)
		{
			LawnApp* aApp = GetApp();
			if (aApp == nullptr)
				return PushResult(theLua, "not ready");
			if (aApp->mBoard == nullptr)
				return PushResult(theLua, "no board");
			return PushResult(theLua, "invalid state");
		}
		if (aBoard->CanPlantAt(static_cast<int32_t>(aCol), static_cast<int32_t>(aRow),
			static_cast<SeedType>(aSeedType)) != PlantingReason::PLANTING_OK)
			return PushResult(theLua, "cannot plant here");
		return PushResult(theLua, nullptr);
	}

	int LuaUseSeed(lua_State* theLua)
	{
		const lua_Integer aSlot = luaL_checkinteger(theLua, 1);
		const lua_Integer aCol = luaL_checkinteger(theLua, 2);
		const lua_Integer aRow = luaL_checkinteger(theLua, 3);
		if (aSlot < 0 || aCol < 0 || aCol >= MAX_GRID_SIZE_X
			|| aRow < 0 || aRow >= MAX_GRID_SIZE_Y)
			return PushResult(theLua, "invalid argument");

		LawnApp* aApp = GetApp();
		if (aApp == nullptr)
			return PushResult(theLua, "not ready");
		Board* aBoard = GetMutableBoard();
		if (aBoard == nullptr)
			return PushResult(theLua, "invalid state");
		if (aBoard->mSeedBank == nullptr || aSlot >= static_cast<lua_Integer>(aBoard->mSeedBank->mNumPackets)
			|| aBoard->mCursorObject == nullptr
			|| aBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_NORMAL)
			return PushResult(theLua, "invalid state");

		SeedPacket& aPacket = aBoard->mSeedBank->mSeedPackets[aSlot];
		if (!aPacket.CanPickUp())
			return PushResult(theLua, "packet not ready");
		SeedType aUseSeedType = aPacket.mPacketType;
		if (aPacket.mPacketType == SeedType::SEED_IMITATER && aPacket.mImitaterType != SeedType::SEED_NONE)
			aUseSeedType = aPacket.mImitaterType;
		if (aUseSeedType == SeedType::SEED_NONE
			|| aBoard->CanPlantAt(static_cast<int32_t>(aCol), static_cast<int32_t>(aRow), aUseSeedType) != PlantingReason::PLANTING_OK)
			return PushResult(theLua, "cannot plant here");

		// Same pickup and planting path as a mouse click on the packet and lawn.
		aPacket.MouseDown(0, 0, 1);
		if (aBoard->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_PLANT_FROM_BANK
			|| aBoard->mCursorObject->mSeedBankIndex != aSlot)
			return PushResult(theLua, "pickup failed");

		const int aCellHeight = aBoard->StageHasPool() || aBoard->StageHasRoof() ? 85 : 100;
		const int aPixelX = aBoard->GridToPixelX(static_cast<int32_t>(aCol), static_cast<int32_t>(aRow)) + 40;
		const int aPixelY = aBoard->GridToPixelY(static_cast<int32_t>(aCol), static_cast<int32_t>(aRow)) + aCellHeight / 2;
		aBoard->MouseDownWithPlant(aPixelX, aPixelY, 1);

		if (aBoard->IsPlantInCursor())
		{
			aBoard->ClearCursor();
			return PushResult(theLua, "planting failed");
		}
		return PushResult(theLua, nullptr);
	}

	int LuaCollectDrops(lua_State* theLua)
	{
		Board* aBoard = GetMutableBoard();
		if (aBoard == nullptr)
			return PushResult(theLua, "invalid state");
		for (Coin* aCoin : aBoard->mCoins)
		{
			if (aCoin == nullptr || aCoin->mDead || aCoin->mIsBeingCollected)
				continue;
			aCoin->MouseDown(0, 0, 1);
		}
		return PushResult(theLua, nullptr);
	}

	int LuaGetChooser(lua_State* theLua)
	{
		LawnApp* aApp = GetApp();
		SeedChooserScreen* aChooser = aApp != nullptr ? aApp->mSeedChooserScreen.get() : nullptr;
		if (aChooser == nullptr || !aChooser->mMouseVisible || aApp->mBoard == nullptr
			|| aApp->mBoard->mSeedBank == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		lua_createtable(theLua, 0, 8);
		const int aNeed = aApp->mBoard->mSeedBank->mNumPackets;
		SetTableInteger(theLua, "need", aNeed);
		SetTableInteger(theLua, "chosen", aChooser->mSeedsInBank);
		SetTableBool(theLua, "busy", aChooser->mSeedsInFlight > 0);
		lua_createtable(theLua, 0, 0);
		int anIndex = 0;
		for (int aSeed = 0; aSeed < NUM_SEED_TYPES; ++aSeed)
		{
			const ChosenSeed& aChoice = aChooser->mChosenSeeds[aSeed];
			if (aChoice.mSeedState != SEED_IN_CHOOSER && aChoice.mSeedState != SEED_IN_BANK)
				continue;
			lua_createtable(theLua, 0, 2);
			SetTableInteger(theLua, "seed", aSeed);
			SetTableBool(theLua, "selected", aChoice.mSeedState == SEED_IN_BANK);
			lua_rawseti(theLua, -2, ++anIndex);
		}
		lua_setfield(theLua, -2, "seeds");
		return 1;
	}

	int LuaPickSeed(lua_State* theLua)
	{
		LawnApp* aApp = GetApp();
		SeedChooserScreen* aChooser = aApp != nullptr ? aApp->mSeedChooserScreen.get() : nullptr;
		const int aSeed = static_cast<int>(luaL_checkinteger(theLua, 1));
		const bool aSelected = lua_isnoneornil(theLua, 2) || lua_toboolean(theLua, 2) != 0;
		if (aChooser == nullptr || !aChooser->mMouseVisible || aApp->mBoard == nullptr
			|| aApp->mBoard->mSeedBank == nullptr)
			return PushResult(theLua, "not choosing seeds");
		if (aSeed < 0 || aSeed >= NUM_SEED_TYPES)
			return PushResult(theLua, "invalid seed type");
		if (aChooser->mSeedsInFlight > 0)
			return PushResult(theLua, "seed animation in progress");
		ChosenSeed& aChoice = aChooser->mChosenSeeds[aSeed];
		if (aSelected)
		{
			if (aChoice.mSeedState == SEED_IN_BANK)
				return PushResult(theLua, nullptr);
			if (aChoice.mSeedState != SEED_IN_CHOOSER)
				return PushResult(theLua, "seed not available");
			if (aChooser->mSeedsInBank >= aApp->mBoard->mSeedBank->mNumPackets)
				return PushResult(theLua, "seed slots full");
			aChooser->ClickedSeedInChooser(aChoice);
			return PushResult(theLua, nullptr);
		}
		if (aChoice.mSeedState == SEED_IN_CHOOSER)
			return PushResult(theLua, nullptr);
		if (aChoice.mSeedState != SEED_IN_BANK)
			return PushResult(theLua, "seed not selected");
		aChooser->ClickedSeedInBank(aChoice);
		return PushResult(theLua, nullptr);
	}

	int LuaStartLevel(lua_State* theLua)
	{
		LawnApp* aApp = GetApp();
		SeedChooserScreen* aChooser = aApp != nullptr ? aApp->mSeedChooserScreen.get() : nullptr;
		if (aChooser == nullptr || !aChooser->mMouseVisible || aApp->mBoard == nullptr)
			return PushResult(theLua, "not choosing seeds");
		if (aChooser->mSeedsInFlight > 0)
			return PushResult(theLua, "seed animation in progress");
		const int aNeed = aApp->mBoard->mSeedBank->mNumPackets;
		if (aChooser->mSeedsInBank < aNeed)
			return PushResult(theLua, "not enough seeds chosen");
		aChooser->OnStartButton();
		if (aApp->GetDialogCount() > 0)
			return PushResult(theLua, "start needs confirmation dialog");
		return PushResult(theLua, nullptr);
	}

	int LuaShovel(lua_State* theLua)
	{
		Board* aBoard = GetMutableBoard();
		const int aCol = static_cast<int>(luaL_checkinteger(theLua, 1));
		const int aRow = static_cast<int>(luaL_checkinteger(theLua, 2));
		if (aBoard == nullptr)
			return PushResult(theLua, "no active playing board");
		if (!aBoard->mShowShovel)
			return PushResult(theLua, "shovel is not available");
		if (aCol < 0 || aCol >= MAX_GRID_SIZE_X || aRow < 0 || aRow >= MAX_GRID_SIZE_Y)
			return PushResult(theLua, "invalid grid cell");
		bool aFound = false;
		for (Plant* aPlant : aBoard->mPlants)
		{
			if (!aPlant->mDead && aPlant->mPlantCol == aCol && aPlant->mRow == aRow)
			{
				aFound = true;
				break;
			}
		}
		if (!aFound)
			return PushResult(theLua, "no plant at cell");
		const int anX = aBoard->GridToPixelX(aCol, aRow) + 40;
		const int aY = aBoard->GridToPixelY(aCol, aRow) + 40;
		aBoard->MouseDownWithTool(anX, aY, 1, CursorType::CURSOR_TYPE_SHOVEL);
		return PushResult(theLua, nullptr);
	}

	int LuaPause(lua_State* theLua)
	{
		Board* aBoard = GetBoard();
		if (aBoard == nullptr)
			return PushResult(theLua, "no board");
		const bool aPause = lua_toboolean(theLua, 1) != 0;
		aBoard->Pause(aPause);
		return PushResult(theLua, nullptr);
	}

	int LuaLlmStart(lua_State* theLua)
	{
		size_t aLength = 0;
		const char* aUrl = luaL_checklstring(theLua, 1, &aLength);
		const std::string anUrl(aUrl, aLength);
		const char* aKey = luaL_checklstring(theLua, 2, &aLength);
		const std::string anApiKey(aKey, aLength);
		const char* aBody = luaL_checklstring(theLua, 3, &aLength);
		const std::string aRequestBody(aBody, aLength);
		std::string anError;
		if (!PvzpLlmHttp::Start(anUrl, anApiKey, aRequestBody, anError))
		{
			lua_pushboolean(theLua, 0);
			lua_pushlstring(theLua, anError.data(), anError.size());
			return 2;
		}
		lua_pushboolean(theLua, 1);
		return 1;
	}

	int LuaLlmBusy(lua_State* theLua)
	{
		lua_pushboolean(theLua, PvzpLlmHttp::Busy() ? 1 : 0);
		return 1;
	}

	int LuaLlmPoll(lua_State* theLua)
	{
		bool anOk = false;
		int aStatus = 0;
		std::string aBody;
		std::string anError;
		if (!PvzpLlmHttp::TakeResult(anOk, aStatus, aBody, anError))
		{
			lua_pushnil(theLua);
			return 1;
		}
		lua_createtable(theLua, 0, 4);
		SetTableBool(theLua, "ok", anOk);
		SetTableInteger(theLua, "status", aStatus);
		lua_pushlstring(theLua, aBody.data(), aBody.size());
		lua_setfield(theLua, -2, "body");
		lua_pushlstring(theLua, anError.data(), anError.size());
		lua_setfield(theLua, -2, "error");
		return 1;
	}

	int LuaHttpStart(lua_State* theLua)
	{
		size_t aLength = 0;
		const char* aMethod = luaL_checklstring(theLua, 1, &aLength);
		std::string theMethod(aMethod, aLength);
		const char* aUrl = luaL_checklstring(theLua, 2, &aLength);
		std::string theUrl(aUrl, aLength);
		std::string theBody;
		if (!lua_isnoneornil(theLua, 3))
		{
			if (lua_type(theLua, 3) != LUA_TSTRING)
				return PushResult(theLua, "HTTP body must be a string");
			const char* aBody = lua_tolstring(theLua, 3, &aLength);
			theBody.assign(aBody, aLength);
		}

		std::vector<std::string> theHeaders;
		if (!lua_isnoneornil(theLua, 4))
		{
			if (!lua_istable(theLua, 4))
				return PushResult(theLua, "HTTP headers must be a table");
			lua_pushnil(theLua);
			while (lua_next(theLua, 4) != 0)
			{
				if (lua_type(theLua, -2) != LUA_TSTRING || lua_type(theLua, -1) != LUA_TSTRING)
				{
					lua_pop(theLua, 2);
					return PushResult(theLua, "HTTP headers must map strings to strings");
				}
				size_t aNameLength = 0;
				size_t aValueLength = 0;
				const char* aNameText = lua_tolstring(theLua, -2, &aNameLength);
				const char* aValueText = lua_tolstring(theLua, -1, &aValueLength);
				std::string aName(aNameText, aNameLength);
				std::string aValue(aValueText, aValueLength);
				if (aName.empty() || aName.size() > 128 || aValue.size() > 4096)
				{
					lua_pop(theLua, 2);
					return PushResult(theLua, "invalid HTTP header size");
				}
				for (char aChar : aName)
				{
					if (!std::isalnum(static_cast<unsigned char>(aChar)) && aChar != '-' && aChar != '_')
					{
						lua_pop(theLua, 2);
						return PushResult(theLua, "invalid HTTP header name");
					}
				}
				if (aValue.find('\r') != std::string::npos || aValue.find('\n') != std::string::npos)
				{
					lua_pop(theLua, 2);
					return PushResult(theLua, "invalid HTTP header value");
				}
				std::string aLower = aName;
				std::transform(aLower.begin(), aLower.end(), aLower.begin(),
					[](unsigned char aChar) { return static_cast<char>(std::tolower(aChar)); });
				if (aLower == "host" || aLower == "content-length" || aLower == "transfer-encoding"
					|| aLower == "connection")
				{
					lua_pop(theLua, 2);
					return PushResult(theLua, "HTTP header is managed by the client");
				}
				theHeaders.push_back(aName + ": " + aValue);
				if (theHeaders.size() > 32)
				{
					lua_pop(theLua, 2);
					return PushResult(theLua, "too many HTTP headers");
				}
				lua_pop(theLua, 1);
			}
		}
		std::string anError;
		if (!PvzpLuaHttp::Start(theMethod, theUrl, theBody, theHeaders, anError))
			return PushResult(theLua, anError.c_str());
		return PushResult(theLua, nullptr);
	}

	int LuaHttpBusy(lua_State* theLua)
	{
		lua_pushboolean(theLua, PvzpLuaHttp::Busy() ? 1 : 0);
		return 1;
	}

	int LuaHttpPoll(lua_State* theLua)
	{
		bool anOk = false;
		int aStatus = 0;
		std::string aBody;
		std::string anError;
		std::string aContentType;
		if (!PvzpLuaHttp::TakeResult(anOk, aStatus, aBody, anError, aContentType))
		{
			lua_pushnil(theLua);
			return 1;
		}
		lua_createtable(theLua, 0, 5);
		SetTableBool(theLua, "ok", anOk);
		SetTableInteger(theLua, "status", aStatus);
		lua_pushlstring(theLua, aBody.data(), aBody.size());
		lua_setfield(theLua, -2, "body");
		lua_pushlstring(theLua, anError.data(), anError.size());
		lua_setfield(theLua, -2, "error");
		lua_pushlstring(theLua, aContentType.data(), aContentType.size());
		lua_setfield(theLua, -2, "content_type");
		return 1;
	}

	int LuaOnEvent(lua_State* theLua)
	{
		size_t aLength = 0;
		const char* aName = luaL_checklstring(theLua, 1, &aLength);
		if (aLength == 0 || aLength > 64)
		{
			lua_pushnil(theLua);
			lua_pushliteral(theLua, "invalid event name");
			return 2;
		}
		luaL_checktype(theLua, 2, LUA_TFUNCTION);
		std::vector<EventSubscription>& aSubscriptions = gEventSubscriptions[theLua];
		if (aSubscriptions.size() >= kMaxEventSubscriptionsPerScript)
		{
			lua_pushnil(theLua);
			lua_pushliteral(theLua, "too many event subscriptions");
			return 2;
		}
		const int aRef = luaL_ref(theLua, LUA_REGISTRYINDEX);
		const int64_t anId = gNextEventSubscriptionId++;
		aSubscriptions.push_back({ anId, std::string(aName, aLength), aRef });
		lua_pushinteger(theLua, static_cast<lua_Integer>(anId));
		return 1;
	}

	int LuaOffEvent(lua_State* theLua)
	{
		const lua_Integer anId = luaL_checkinteger(theLua, 1);
		auto anIt = gEventSubscriptions.find(theLua);
		if (anIt == gEventSubscriptions.end())
			return PushResult(theLua, "subscription not found");
		std::vector<EventSubscription>& aSubscriptions = anIt->second;
		for (auto aSubIt = aSubscriptions.begin(); aSubIt != aSubscriptions.end(); ++aSubIt)
		{
			if (aSubIt->mId != anId)
				continue;
			luaL_unref(theLua, LUA_REGISTRYINDEX, aSubIt->mFunctionRef);
			aSubscriptions.erase(aSubIt);
			return PushResult(theLua, nullptr);
		}
		return PushResult(theLua, "subscription not found");
	}

	int LuaRequestReload(lua_State* theLua)
	{
		if (gCallingScript != nullptr)
			gCallingScript->mReloadRequested = true;
		lua_pushboolean(theLua, 1);
		return 1;
	}

	std::string NormalizeLuaPath(const std::filesystem::path& thePath)
	{
		std::string aPath = Sexy::PathToU8(thePath);
		std::replace(aPath.begin(), aPath.end(), '\\', '/');
		return aPath;
	}

	void SetupLuaState(lua_State* theLua, const ScriptInstance& theScript)
	{
		luaL_openlibs(theLua);
		lua_sethook(theLua, &LuaInstructionHook, LUA_MASKCOUNT, kScriptInstructionStep);

		lua_getglobal(theLua, "package");
		if (lua_istable(theLua, -1))
		{
			lua_getfield(theLua, -1, "path");
			const char* anOldPath = lua_tostring(theLua, -1);
			std::string aPath = NormalizeLuaPath(theScript.mFolder) + "/?.lua;"
				+ NormalizeLuaPath(theScript.mFolder) + "/?/init.lua;"
				+ NormalizeLuaPath(gScriptDirectory) + "/?.lua";
			if (anOldPath != nullptr && *anOldPath != '\0')
			{
				aPath += ';';
				aPath += anOldPath;
			}
			lua_pop(theLua, 1);
			lua_pushlstring(theLua, aPath.data(), aPath.size());
			lua_setfield(theLua, -2, "path");
		}
		lua_pop(theLua, 1);

		lua_newtable(theLua);
		lua_pushinteger(theLua, 10);
		lua_setfield(theLua, -2, "api_version");
		lua_pushstring(theLua, NormalizeLuaPath(gScriptDirectory).c_str());
		lua_setfield(theLua, -2, "scripts_dir");
		lua_pushstring(theLua, NormalizeLuaPath(theScript.mFolder).c_str());
		lua_setfield(theLua, -2, "script_dir");

		const struct { const char* mName; lua_CFunction mFunction; } aFunctions[] = {
			{ "get_version", &LuaGetVersion },
			{ "app", &LuaGetApp },
			{ "board", &LuaGetBoard },
			{ "player", &LuaGetPlayer },
			{ "list_scripts", &LuaListScripts },
			{ "seed_packet_count", &LuaGetSeedPacketCount },
			{ "seed_packet", &LuaGetSeedPacket },
			{ "plants", &LuaGetPlants },
			{ "terrain", &LuaGetTerrain },
			{ "zombies", &LuaGetZombies },
			{ "grid_items", &LuaGetGridItems },
			{ "lawn_mowers", &LuaGetLawnMowers },
			{ "projectiles", &LuaGetProjectiles },
			{ "coins", &LuaGetCoins },
			{ "dialogs", &LuaGetDialogs },
			{ "press_dialog_button", &LuaPressDialogButton },
			{ "set_tree_wisdom_text", &LuaSetTreeWisdomText },
			{ "set_tree_wisdom_hold", &LuaSetTreeWisdomHold },
			{ "use_seed", &LuaUseSeed },
			{ "can_plant", &LuaCanPlant },
			{ "collect_drops", &LuaCollectDrops },
			{ "chooser", &LuaGetChooser },
			{ "pick_seed", &LuaPickSeed },
			{ "start_level", &LuaStartLevel },
			{ "shovel", &LuaShovel },
			{ "pause", &LuaPause },
			{ "llm_start", &LuaLlmStart },
			{ "llm_busy", &LuaLlmBusy },
			{ "llm_poll", &LuaLlmPoll },
			{ "http_start", &LuaHttpStart },
			{ "http_busy", &LuaHttpBusy },
			{ "http_poll", &LuaHttpPoll },
			{ "on", &LuaOnEvent },
			{ "off", &LuaOffEvent },
			{ "reload", &LuaRequestReload },
			{ "log", &LuaLog },
			{ "ui_input_text", &LuaUiInputText },
			{ "ui_input_text_multiline", &LuaUiInputTextMultiline },
		};
		for (const auto& aFunction : aFunctions)
		{
			lua_pushcfunction(theLua, aFunction.mFunction);
			lua_setfield(theLua, -2, aFunction.mName);
		}
		lua_setglobal(theLua, "pvz");
		PvzpLuaReflection::Install(theLua);

		const struct { const char* mName; GameScenes mValue; } aSceneConstants[] = {
			{ "SCENE_LOADING", GameScenes::SCENE_LOADING },
			{ "SCENE_MENU", GameScenes::SCENE_MENU },
			{ "SCENE_LEVEL_INTRO", GameScenes::SCENE_LEVEL_INTRO },
			{ "SCENE_PLAYING", GameScenes::SCENE_PLAYING },
			{ "SCENE_ZOMBIES_WON", GameScenes::SCENE_ZOMBIES_WON },
			{ "SCENE_AWARD", GameScenes::SCENE_AWARD },
			{ "SCENE_CREDIT", GameScenes::SCENE_CREDIT },
			{ "SCENE_CHALLENGE", GameScenes::SCENE_CHALLENGE },
		};
		for (const auto& aConstant : aSceneConstants)
		{
			lua_pushinteger(theLua, static_cast<lua_Integer>(aConstant.mValue));
			lua_setglobal(theLua, aConstant.mName);
		}

		lua_pushcfunction(theLua, &LuaLog);
		lua_setglobal(theLua, "print");

		LoadImGuiBindings(theLua);
		LoadImDrawListBindings(theLua);

		// The host owns frame management; scripts must not re-enter it.
		lua_getglobal(theLua, "imgui");
		if (lua_istable(theLua, -1))
		{
			for (const char* aName : { "NewFrame", "EndFrame", "Render", "GetDrawData", "DestroyContext" })
			{
				lua_pushnil(theLua);
				lua_setfield(theLua, -2, aName);
			}
		}
		lua_pop(theLua, 1);
	}

	void UnloadLuaState(lua_State* theLua)
	{
		if (theLua == nullptr)
			return;
		CallLuaFunction(theLua, "on_unload", false);
		lua_close(theLua);
		gEventSubscriptions.erase(theLua);
	}

		bool ReadTextFile(const std::filesystem::path& thePath, std::string& theText)
	{
		std::ifstream aFile(thePath, std::ios::binary);
		if (!aFile)
			return false;
		theText.assign(std::istreambuf_iterator<char>(aFile), std::istreambuf_iterator<char>());
		return true;
	}

	std::string ReadManifestName(const std::filesystem::path& thePath)
	{
		std::string aText;
		if (!ReadTextFile(thePath, aText))
			return {};
		size_t aSearch = 0;
		while (true)
		{
			const size_t aKey = aText.find("\"name\"", aSearch);
			if (aKey == std::string::npos)
				return {};
			aSearch = aKey + 6;
			size_t aPos = aSearch;
			while (aPos < aText.size() && std::isspace(static_cast<unsigned char>(aText[aPos])))
				++aPos;
			if (aPos >= aText.size() || aText[aPos] != ':')
				continue;
			++aPos;
			while (aPos < aText.size() && std::isspace(static_cast<unsigned char>(aText[aPos])))
				++aPos;
			if (aPos >= aText.size() || aText[aPos] != '"')
				continue;
			++aPos;
			std::string aResult;
			while (aPos < aText.size())
			{
				const char aChar = aText[aPos++];
				if (aChar == '"')
					return aResult;
				if (aChar == '\\' && aPos < aText.size())
				{
					const char aEscaped = aText[aPos++];
					switch (aEscaped)
					{
					case 'n': aResult += '\n'; break;
					case 'r': aResult += '\r'; break;
					case 't': aResult += '\t'; break;
					default: aResult += aEscaped; break;
					}
				}
				else
				{
					aResult += aChar;
				}
			}
			return {};
		}
	}

	struct ScriptFolder
	{
		std::filesystem::path mFolder;
		std::string mName;
	};

	std::vector<ScriptFolder> DiscoverScriptFolders()
	{
		std::vector<ScriptFolder> aResult;
		std::error_code aDirectoryError;
		std::filesystem::directory_iterator anIterator(gScriptDirectory, aDirectoryError);
		const std::filesystem::directory_iterator anEnd;
		while (!aDirectoryError && anIterator != anEnd)
		{
			std::error_code aFileError;
			if (anIterator->is_directory(aFileError) && !aFileError)
			{
				const std::filesystem::path aFolder = anIterator->path();
				const std::filesystem::path aEntry = aFolder / "main.lua";
				const std::filesystem::path aManifest = aFolder / "script.json";
				std::error_code aEntryError;
				std::error_code aManifestError;
				if (std::filesystem::is_regular_file(aEntry, aEntryError) && !aEntryError
					&& std::filesystem::is_regular_file(aManifest, aManifestError) && !aManifestError)
				{
					std::string aName = ReadManifestName(aManifest);
					if (aName.empty())
						aName = Sexy::PathToU8(aFolder.filename());
					aResult.push_back({ aFolder, std::move(aName) });
				}
			}
			anIterator.increment(aDirectoryError);
		}
		std::sort(aResult.begin(), aResult.end(), [](const ScriptFolder& theLeft, const ScriptFolder& theRight)
		{
			return Sexy::PathToU8(theLeft.mFolder.filename()) < Sexy::PathToU8(theRight.mFolder.filename());
		});
		return aResult;
	}

	void CloseScriptState(ScriptInstance& theScript)
	{
		if (theScript.mLua == nullptr)
			return;
		gCallingScript = &theScript;
		UnloadLuaState(theScript.mLua);
		gCallingScript = nullptr;
		theScript.mLua = nullptr;
	}

	bool ReloadScript(ScriptInstance& theScript)
	{
		std::string aCode;
		if (!ReadTextFile(theScript.mEntryPath, aCode))
		{
			CloseScriptState(theScript);
			theScript.mError = true;
			PvzpLogLn("[lua] failed to read script: {}", Sexy::PathToU8(theScript.mEntryPath));
			return false;
		}

		lua_State* aNewLua = luaL_newstate();
		if (aNewLua == nullptr)
		{
			theScript.mError = true;
			PvzpLogLn("[lua] failed to allocate Lua state for {}", theScript.mName);
			return false;
		}
		SetupLuaState(aNewLua, theScript);
		const std::string aChunkName = "@" + NormalizeLuaPath(theScript.mEntryPath);

		gCallingScript = &theScript;
		ArmInstructionBudget();
		if (luaL_loadbufferx(aNewLua, aCode.data(), aCode.size(), aChunkName.c_str(), "t") != LUA_OK)
		{
			SetLuaError("load", aNewLua);
			gEventSubscriptions.erase(aNewLua);
			lua_close(aNewLua);
			gCallingScript = nullptr;
			theScript.mError = true;
			return false;
		}
		if (lua_pcall(aNewLua, 0, 0, 0) != LUA_OK)
		{
			SetLuaError("load", aNewLua);
			gEventSubscriptions.erase(aNewLua);
			lua_close(aNewLua);
			gCallingScript = nullptr;
			theScript.mError = true;
			return false;
		}
		gInstructionBudget = 0;
		if (!CallLuaFunction(aNewLua, "on_load", false))
		{
			gCallingScript = nullptr;
			gEventSubscriptions.erase(aNewLua);
			lua_close(aNewLua);
			theScript.mError = true;
			return false;
		}
		gCallingScript = nullptr;

		lua_State* anOldLua = theScript.mLua;
		theScript.mLua = aNewLua;
		theScript.mError = false;
		theScript.mReloadRequested = false;
		theScript.mNextTickMs = 0;
		theScript.mLastTickMs = 0;
		if (anOldLua != nullptr)
		{
			UnloadLuaState(anOldLua);
			theScript.mReloadRequested = false;
		}
		PvzpLogLn("[lua] loaded {} ({})", theScript.mName, Sexy::PathToU8(theScript.mEntryPath));
		return true;
	}

	void RefreshScripts(bool theForce)
	{
		const std::vector<ScriptFolder> aFolders = DiscoverScriptFolders();

		for (auto anIterator = gScripts.begin(); anIterator != gScripts.end();)
		{
			const bool aFound = std::any_of(aFolders.begin(), aFolders.end(),
				[&](const ScriptFolder& theFolder) { return theFolder.mFolder == anIterator->mFolder; });
			if (aFound)
			{
				++anIterator;
				continue;
			}
			CloseScriptState(*anIterator);
			anIterator = gScripts.erase(anIterator);
		}

		for (const ScriptFolder& aFolder : aFolders)
		{
			auto anIterator = std::find_if(gScripts.begin(), gScripts.end(),
				[&](const ScriptInstance& theScript) { return theScript.mFolder == aFolder.mFolder; });
			if (anIterator == gScripts.end())
			{
				ScriptInstance aScript;
				aScript.mFolder = aFolder.mFolder;
				aScript.mEntryPath = aFolder.mFolder / "main.lua";
				aScript.mManifestPath = aFolder.mFolder / "script.json";
				aScript.mName = aFolder.mName;
				gScripts.push_back(std::move(aScript));
				anIterator = std::prev(gScripts.end());
			}

			ScriptInstance& aScript = *anIterator;
			aScript.mName = aFolder.mName;
			std::error_code aStampError;
			const std::filesystem::file_time_type aWriteTime = std::filesystem::last_write_time(aScript.mEntryPath, aStampError);
			if (aStampError)
				continue;
			const uintmax_t aSize = std::filesystem::file_size(aScript.mEntryPath, aStampError);
			if (aStampError)
				continue;
			const bool aChanged = !aScript.mStampValid || aWriteTime != aScript.mWriteTime || aSize != aScript.mSize;
			if (!theForce && !aChanged && !aScript.mReloadRequested)
				continue;
			aScript.mStampValid = true;
			aScript.mWriteTime = aWriteTime;
			aScript.mSize = aSize;
			ReloadScript(aScript);
		}

		std::sort(gScripts.begin(), gScripts.end(), [](const ScriptInstance& theLeft, const ScriptInstance& theRight)
		{
			return Sexy::PathToU8(theLeft.mFolder.filename()) < Sexy::PathToU8(theRight.mFolder.filename());
		});
	}

	struct ScriptUiEvent
	{
		std::string mId;
		bool mHasBool = false;
		bool mBool = false;
		bool mHasString = false;
		std::string mString;
	};

	void DrawScriptUi(ScriptInstance& theScript)
	{
		lua_State* aLua = theScript.mLua;
		if (aLua == nullptr)
			return;
		lua_getglobal(aLua, "on_imgui");
		if (lua_isfunction(aLua, -1))
		{
			ArmInstructionBudget();
			gCallingScript = &theScript;
			const int aCallResult = lua_pcall(aLua, 0, 0, 0);
			gCallingScript = nullptr;
			if (aCallResult != LUA_OK)
			{
				SetLuaError("on_imgui", aLua);
				theScript.mError = true;
			}
			return;
		}
		lua_pop(aLua, 1);
		lua_getglobal(aLua, "ui_layout");
		if (!lua_isfunction(aLua, -1))
		{
			lua_pop(aLua, 1);
			ImGui::TextUnformatted("This script does not define ui_layout().");
			return;
		}
		ArmInstructionBudget();
		gCallingScript = &theScript;
		const int aCallResult = lua_pcall(aLua, 0, 1, 0);
		gCallingScript = nullptr;
		if (aCallResult != LUA_OK)
		{
			SetLuaError("ui_layout", aLua);
			theScript.mError = true;
			return;
		}
		if (!lua_istable(aLua, -1))
		{
			lua_pop(aLua, 1);
			ImGui::TextUnformatted("ui_layout() must return a table.");
			theScript.mError = true;
			return;
		}

		std::vector<ScriptUiEvent> aEvents;
		const int aCount = static_cast<int>(lua_rawlen(aLua, -1));
		for (int i = 1; i <= aCount; ++i)
		{
			lua_rawgeti(aLua, -1, i);
			if (!lua_istable(aLua, -1))
			{
				lua_pop(aLua, 1);
				continue;
			}

			auto ReadString = [&](const char* theKey)
			{
				std::string aValue;
				lua_getfield(aLua, -1, theKey);
				if (lua_isstring(aLua, -1))
				{
					size_t aLength = 0;
					const char* aText = lua_tolstring(aLua, -1, &aLength);
					aValue.assign(aText, aLength);
				}
				lua_pop(aLua, 1);
				return aValue;
			};

			const std::string aType = ReadString("type");
			ImGui::PushID(i);
			if (aType == "text")
			{
				const std::string aText = ReadString("text");
				ImGui::TextUnformatted(aText.c_str());
			}
			else if (aType == "separator")
			{
				ImGui::Separator();
			}
			else if (aType == "checkbox")
			{
				const std::string aId = ReadString("id");
				std::string aLabel = ReadString("label");
				if (aLabel.empty())
					aLabel = aId;
				bool aChecked = false;
				lua_getfield(aLua, -1, "value");
				aChecked = lua_toboolean(aLua, -1) != 0;
				lua_pop(aLua, 1);
				if (ImGui::Checkbox(aLabel.c_str(), &aChecked))
					aEvents.push_back({ aId, true, aChecked });
			}
			else if (aType == "button")
			{
				const std::string aId = ReadString("id");
				const std::string aLabel = ReadString("label");
				if (ImGui::Button(aLabel.c_str()))
					aEvents.push_back({ aId, false, false });
			}
			else if (aType == "input")
			{
				const std::string aId = ReadString("id");
				std::string aLabel = ReadString("label");
				if (aLabel.empty())
					aLabel = aId;
				std::string aValue = ReadString("value");
				bool aPassword = false;
				lua_getfield(aLua, -1, "password");
				aPassword = lua_toboolean(aLua, -1) != 0;
				lua_pop(aLua, 1);
				char aBuffer[2048] = {};
				const size_t aCopyLength = std::min(aValue.size(), sizeof(aBuffer) - 1);
				std::memcpy(aBuffer, aValue.data(), aCopyLength);
				const ImGuiInputTextFlags aFlags = aPassword ? ImGuiInputTextFlags_Password : 0;
				if (ImGui::InputText(aLabel.c_str(), aBuffer, sizeof(aBuffer), aFlags))
				{
					ScriptUiEvent anEvent;
					anEvent.mId = aId;
					anEvent.mHasString = true;
					anEvent.mString = aBuffer;
					aEvents.push_back(std::move(anEvent));
				}
			}
			else if (aType == "log")
			{
				const std::string aId = ReadString("id");
				float aHeight = 0.0f;
				lua_getfield(aLua, -1, "height");
				if (lua_isnumber(aLua, -1))
					aHeight = static_cast<float>(lua_tonumber(aLua, -1));
				lua_pop(aLua, 1);
				std::vector<std::string> aLines;
				lua_getfield(aLua, -1, "lines");
				if (lua_istable(aLua, -1))
				{
					const int aLineCount = static_cast<int>(lua_rawlen(aLua, -1));
					aLines.reserve(static_cast<size_t>(aLineCount));
					for (int aLineIndex = 1; aLineIndex <= aLineCount; ++aLineIndex)
					{
						lua_rawgeti(aLua, -1, aLineIndex);
						if (lua_isstring(aLua, -1))
						{
							size_t aLength = 0;
							const char* aText = lua_tolstring(aLua, -1, &aLength);
							aLines.emplace_back(aText, aLength);
						}
						lua_pop(aLua, 1);
					}
				}
				lua_pop(aLua, 1);
				std::string aLogText;
				for (auto aLine = aLines.rbegin(); aLine != aLines.rend(); ++aLine)
				{
					aLogText += *aLine;
					aLogText += '\n';
				}
				if (aLogText.empty())
					aLogText = "(no log yet)";
				std::vector<char> aBuffer(aLogText.begin(), aLogText.end());
				aBuffer.push_back('\0');
				const std::string aLabel = "##" + aId;
				const float aAvailableHeight = ImGui::GetContentRegionAvail().y;
				const float aLogHeight = aHeight > 0.0f ? aHeight : std::max(60.0f, aAvailableHeight);
				ImGui::InputTextMultiline(aLabel.c_str(), aBuffer.data(), aBuffer.size(),
					ImVec2(ImGui::GetContentRegionAvail().x, aLogHeight), ImGuiInputTextFlags_ReadOnly);
			}
			else if (!aType.empty())
			{
				ImGui::Text("Unsupported control: %s", aType.c_str());
			}
			ImGui::PopID();
			lua_pop(aLua, 1);
		}
		lua_pop(aLua, 1);

		for (const ScriptUiEvent& anEvent : aEvents)
		{
			lua_getglobal(aLua, "on_ui_event");
			if (!lua_isfunction(aLua, -1))
			{
				lua_pop(aLua, 1);
				continue;
			}
			lua_pushlstring(aLua, anEvent.mId.data(), anEvent.mId.size());
			int anArgCount = 1;
			if (anEvent.mHasString)
			{
				lua_pushlstring(aLua, anEvent.mString.data(), anEvent.mString.size());
				anArgCount = 2;
			}
			else if (anEvent.mHasBool)
			{
				lua_pushboolean(aLua, anEvent.mBool ? 1 : 0);
				anArgCount = 2;
			}
			ArmInstructionBudget();
			gCallingScript = &theScript;
			const int anEventResult = lua_pcall(aLua, anArgCount, 0, 0);
			gCallingScript = nullptr;
			if (anEventResult != LUA_OK)
			{
				SetLuaError("on_ui_event", aLua);
				theScript.mError = true;
				break;
			}
			if (theScript.mReloadRequested)
				gReloadCheckScheduled = true;
		}
	}

	void TickInternal()
	{
		if (gShuttingDown || !gVmEnabled || gScriptsUnloaded)
			return;

		const uint64_t aNow = NowMs();
		if (gReloadCheckScheduled || aNow >= gNextReloadCheckMs)
		{
			gReloadCheckScheduled = false;
			gNextReloadCheckMs = aNow + kScriptReloadCheckMs;
			RefreshScripts(false);
		}

		for (ScriptInstance& aScript : gScripts)
		{
			if (aScript.mLua == nullptr || aScript.mError)
				continue;
			if (aScript.mNextTickMs == 0)
				aScript.mNextTickMs = aNow;
			if (aNow < aScript.mNextTickMs)
				continue;

			double aDeltaMs = 0.0;
			if (aScript.mLastTickMs != 0)
				aDeltaMs = static_cast<double>(aNow - aScript.mLastTickMs);
			aScript.mLastTickMs = aNow;
			aScript.mNextTickMs = aNow + kScriptTickIntervalMs;

			gCallingScript = &aScript;
			const bool aOk = CallLuaFunction(aScript.mLua, "on_tick", false, true, aDeltaMs);
			gCallingScript = nullptr;
			if (!aOk)
				aScript.mError = true;
			if (aScript.mReloadRequested)
				gReloadCheckScheduled = true;
		}
	}

	void DispatchGameEvents()
	{
		size_t aProcessed = 0;
		while (!gEventQueue.empty() && aProcessed < kMaxQueuedGameEvents)
		{
			QueuedGameEvent anEvent = std::move(gEventQueue.front());
			gEventQueue.pop_front();
			++aProcessed;

			for (ScriptInstance& aScript : gScripts)
			{
				if (aScript.mLua == nullptr || aScript.mError)
					continue;
				lua_State* aLua = aScript.mLua;
				auto aMapIt = gEventSubscriptions.find(aLua);
				if (aMapIt == gEventSubscriptions.end())
					continue;
				std::vector<int64_t> aIds;
				for (const EventSubscription& aSubscription : aMapIt->second)
				{
					if (aSubscription.mName == anEvent.mName)
						aIds.push_back(aSubscription.mId);
				}

				for (int64_t anId : aIds)
				{
					auto aCurrentMapIt = gEventSubscriptions.find(aLua);
					if (aCurrentMapIt == gEventSubscriptions.end())
						break;
					auto aSubIt = std::find_if(aCurrentMapIt->second.begin(), aCurrentMapIt->second.end(),
						[anId](const EventSubscription& aSubscription) { return aSubscription.mId == anId; });
					if (aSubIt == aCurrentMapIt->second.end())
						continue;
					lua_rawgeti(aLua, LUA_REGISTRYINDEX, aSubIt->mFunctionRef);
					if (!lua_isfunction(aLua, -1))
					{
						lua_pop(aLua, 1);
						continue;
					}
					lua_createtable(aLua, 0, 6);
					SetTableString(aLua, "event", anEvent.mName);
					SetTableInteger(aLua, "a", anEvent.mA);
					SetTableInteger(aLua, "b", anEvent.mB);
					SetTableInteger(aLua, "c", anEvent.mC);
					SetTableInteger(aLua, "d", anEvent.mD);
					ArmInstructionBudget();
					ScriptInstance* aPreviousCallingScript = gCallingScript;
					gCallingScript = &aScript;
					const int aResult = lua_pcall(aLua, 1, 0, 0);
					gCallingScript = aPreviousCallingScript;
					if (aResult != LUA_OK)
					{
						SetLuaError("event callback", aLua);
						aScript.mError = true;
						break;
					}
					if (aScript.mReloadRequested)
						gReloadCheckScheduled = true;
				}
			}
		}
		if (!gEventQueue.empty() && aProcessed >= kMaxQueuedGameEvents)
		{
			gEventQueue.clear();
			PvzpLogLn("[lua] event dispatch budget exceeded; queue cleared");
		}
	}

	void DrawManagerWindow()
	{
		ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(400, 320), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Lua VM Manager"))
		{
			ImGui::End();
			return;
		}

		if (ImGui::BeginTabBar("LuaScriptTabs"))
		{
			if (ImGui::BeginTabItem("main"))
			{
				if (ImGui::Button("Unload all scripts"))
					PvzpLuaScriptHost::UnloadAllScripts();
				ImGui::SameLine();
				if (ImGui::Button("Reload all scripts"))
					PvzpLuaScriptHost::ReloadAllScripts();
				ImGui::Separator();
				ImGui::TextUnformatted("Lua 5.4 script host");
				if (gScriptsUnloaded)
					ImGui::TextUnformatted("All scripts are unloaded.");
				else if (gScripts.empty())
					ImGui::TextUnformatted("No scripts loaded.");
				else
					ImGui::Text("%d script(s) loaded.", static_cast<int>(gScripts.size()));
				if (!gScriptDirectory.empty())
				{
					ImGui::Separator();
					const std::string aDirectory = Sexy::PathToU8(gScriptDirectory);
					ImGui::TextWrapped("Scripts directory: %s", aDirectory.c_str());
					ImGui::TextUnformatted("Each script lives in its own folder with script.json and main.lua.");
				}
				ImGui::EndTabItem();
			}

			for (ScriptInstance& aScript : gScripts)
			{
				std::string aTabName = aScript.mName.empty()
					? Sexy::PathToU8(aScript.mFolder.filename()) : aScript.mName;
				if (!ImGui::BeginTabItem(aTabName.c_str()))
					continue;
				if (aScript.mError)
					ImGui::TextUnformatted("Script error. Reload all scripts or edit the script.");
				else if (aScript.mLua == nullptr)
					ImGui::TextUnformatted("Script is not loaded.");
				else
					DrawScriptUi(aScript);
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}

		ImGui::End();
	}
}

namespace PvzpLuaScriptHost
{
	void Initialize()
	{
		if (!gScriptDirectory.empty())
			return;
		if (GetApp() == nullptr)
			return;

		gScriptDirectory = Sexy::PathFromU8(Sexy::GetAppDataPath("scripts"));
		std::error_code anError;
		std::filesystem::create_directories(gScriptDirectory, anError);
		PvzpLogLn("[lua] scripts directory: {}", Sexy::PathToU8(gScriptDirectory));
		LoadVmEnabledPreference();
		PvzpImGuiHost::Initialize();
		if (!PvzpImGuiHost::IsInitialized())
			PvzpLogLn("[lua] ImGui initialization failed; the manager cannot draw");
		ReloadAllScripts();
	}

	void Tick()
	{
		if (!gVmEnabled)
			return;

		TickInternal();
		DispatchGameEvents();
	}

	void EmitEvent(const char* theName, int theA, int theB, int theC, int theD)
	{
		if (gShuttingDown || !gVmEnabled || gScriptsUnloaded || gScripts.empty()
			|| theName == nullptr || theName[0] == '\0')
			return;
		if (gEventQueue.size() >= kMaxQueuedGameEvents)
			return;
		gEventQueue.push_back({ theName, theA, theB, theC, theD });
	}

	void RenderImGui()
	{
		if (!PvzpImGuiHost::IsInitialized())
			return;
		PvzpImGuiHost::NewFrame();
		if (gVmEnabled)
			DrawManagerWindow();
		PvzpImGuiHost::Render();
	}

	void Shutdown()
	{
		gShuttingDown = true;
		PvzpLlmHttp::Shutdown();
		PvzpLuaHttp::Shutdown();
		for (ScriptInstance& aScript : gScripts)
			CloseScriptState(aScript);
		gScripts.clear();
		gEventQueue.clear();
		gScriptsUnloaded = false;
		PvzpImGuiHost::Shutdown();
	}

	bool IsVmEnabled()
	{
		return gVmEnabled;
	}

	void SetVmEnabled(bool theEnabled)
	{
		if (gVmEnabled == theEnabled)
			return;

		gVmEnabled = theEnabled;
		SaveVmEnabledPreference();
		gReloadCheckScheduled = true;
		gNextReloadCheckMs = 0;

		if (!theEnabled)
		{
			PvzpLlmHttp::Shutdown();
			PvzpLuaHttp::Shutdown();
			for (ScriptInstance& aScript : gScripts)
				CloseScriptState(aScript);
			gScripts.clear();
			gEventQueue.clear();
			gScriptsUnloaded = false;
			PvzpLogLn("[lua] VM disabled");
			return;
		}

		gScriptsUnloaded = false;
		PvzpLogLn("[lua] VM enabled");
		ReloadAllScripts();
	}

	void UnloadAllScripts()
	{
		if (!gVmEnabled || gScriptsUnloaded)
			return;

		for (ScriptInstance& aScript : gScripts)
			CloseScriptState(aScript);
		gScripts.clear();
		gEventQueue.clear();
		gScriptsUnloaded = true;
		gReloadCheckScheduled = false;
		PvzpLogLn("[lua] all scripts unloaded");
	}

	void ReloadAllScripts()
	{
		if (!gVmEnabled)
			return;

		for (ScriptInstance& aScript : gScripts)
			CloseScriptState(aScript);
		gScripts.clear();
		gScriptsUnloaded = false;
		gReloadCheckScheduled = false;
		gNextReloadCheckMs = NowMs() + kScriptReloadCheckMs;
		PvzpLogLn("[lua] reloading all scripts");
		RefreshScripts(true);
	}
}
