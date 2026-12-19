#include "Plugin/PvzpLuaScriptHost.h"
#include "Plugin/PvzpImGuiHost.h"

#include "LawnApp.h"
#include "Lawn/Board.h"
#include "Lawn/Challenge.h"
#include "Lawn/Coin.h"
#include "Lawn/CursorObject.h"
#include "Lawn/GridItem.h"
#include "Lawn/Plant.h"
#include "Lawn/Projectile.h"
#include "Lawn/SeedPacket.h"
#include "Lawn/System/PlayerInfo.h"
#include "Lawn/Zombie.h"
#include "FileSystem.h"
#include "PvzpLib/PvzpLog.h"
#include "ProjectVersion.h"

#include "lua.hpp"
#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

void LoadImGuiBindings(lua_State* theLua);
void LoadImDrawListBindings(lua_State* theLua);

namespace
{
	constexpr uint32_t kScriptTickIntervalMs = 100;
	constexpr uint64_t kScriptReloadCheckMs = 500;
	constexpr uint32_t kScriptInstructionStep = 100000;
	constexpr uint32_t kScriptInstructionBudget = 20 * 1000 * 1000;

	lua_State* gLua = nullptr;
	std::filesystem::path gScriptDirectory;
	std::filesystem::path gScriptPath;
	std::filesystem::file_time_type gScriptWriteTime{};
	uintmax_t gScriptSize = 0;
	bool gScriptStampValid = false;
	bool gScriptExists = false;
	bool gScriptError = false;
	bool gReloadRequested = false;
	bool gReloadCheckScheduled = true;
	bool gShuttingDown = false;
	bool gVmEnabled = true;
	bool gScriptsUnloaded = false;
	uint64_t gNextTickMs = 0;
	uint64_t gNextReloadCheckMs = 0;
	uint64_t gLastTickMs = 0;
	uint32_t gInstructionBudget = 0;

	uint64_t NowMs()
	{
		using namespace std::chrono;
		return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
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
		lua_createtable(theLua, 0, 8);
		SetTableInteger(theLua, "game_scene", static_cast<lua_Integer>(aApp->mGameScene));
		SetTableInteger(theLua, "game_mode", static_cast<lua_Integer>(aApp->mGameMode));
		SetTableBool(theLua, "board_available", aApp->mBoard != nullptr);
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
		SetTableInteger(theLua, "coins", aPlayer->mCoins);
		SetTableInteger(theLua, "level", aPlayer->mLevel);
		SetTableInteger(theLua, "finished_adventure", static_cast<lua_Integer>(aPlayer->mFinishedAdventure));
		SetTableInteger(theLua, "num_potted_plants", aPlayer->mNumPottedPlants > 0 ? aPlayer->mNumPottedPlants : 0);
		SetTableBool(theLua, "has_unlocked_minigames", aPlayer->mHasUnlockedMinigames != 0);
		SetTableBool(theLua, "has_unlocked_puzzle_mode", aPlayer->mHasUnlockedPuzzleMode != 0);
		SetTableBool(theLua, "has_unlocked_survival_mode", aPlayer->mHasUnlockedSurvivalMode != 0);
		return 1;
	}

	int LuaListScripts(lua_State* theLua)
	{
		std::vector<std::filesystem::path> aPaths;
		std::error_code aDirectoryError;
		std::filesystem::directory_iterator anIterator(gScriptDirectory, aDirectoryError);
		const std::filesystem::directory_iterator anEnd;
		while (!aDirectoryError && anIterator != anEnd)
		{
			std::error_code aFileError;
			const bool aRegularFile = anIterator->is_regular_file(aFileError);
			if (!aFileError && aRegularFile && anIterator->path().extension() == ".lua")
				aPaths.push_back(anIterator->path());
			anIterator.increment(aDirectoryError);
		}
		std::sort(aPaths.begin(), aPaths.end(), [](const std::filesystem::path& theLeft,
			const std::filesystem::path& theRight)
		{
			return Sexy::PathToU8(theLeft.filename()) < Sexy::PathToU8(theRight.filename());
		});

		lua_createtable(theLua, static_cast<int>(aPaths.size()), 0);
		lua_Integer anIndex = 0;
		for (const std::filesystem::path& aPath : aPaths)
		{
			const bool aActive = gLua != nullptr && aPath == gScriptPath;
			bool aHasTick = false;
			bool aHasImGui = false;
			if (aActive)
			{
				lua_getglobal(gLua, "on_tick");
				aHasTick = lua_isfunction(gLua, -1);
				lua_pop(gLua, 1);
				lua_getglobal(gLua, "on_imgui");
				aHasImGui = lua_isfunction(gLua, -1);
				lua_pop(gLua, 1);
			}

			std::error_code aSizeError;
			const uintmax_t aSize = std::filesystem::file_size(aPath, aSizeError);
			lua_createtable(theLua, 0, 6);
			const std::string aName = Sexy::PathToU8(aPath.filename());
			lua_pushlstring(theLua, aName.data(), aName.size());
			lua_setfield(theLua, -2, "name");
			SetTableInteger(theLua, "size", aSizeError ? -1 : static_cast<lua_Integer>(aSize));
			SetTableBool(theLua, "active", aActive);
			SetTableBool(theLua, "has_tick", aHasTick);
			SetTableBool(theLua, "has_imgui", aHasImGui);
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
			lua_rawseti(theLua, 1, lua_rawlen(theLua, 1));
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
			lua_rawseti(theLua, 1, lua_rawlen(theLua, 1));
		}
		return 1;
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

	int LuaRequestReload(lua_State* theLua)
	{
		gReloadRequested = true;
		lua_pushboolean(theLua, 1);
		return 1;
	}

	std::string NormalizeLuaPath(const std::filesystem::path& thePath)
	{
		std::string aPath = Sexy::PathToU8(thePath);
		std::replace(aPath.begin(), aPath.end(), '\\', '/');
		return aPath;
	}

	void SetupLuaState(lua_State* theLua)
	{
		luaL_openlibs(theLua);
		lua_sethook(theLua, &LuaInstructionHook, LUA_MASKCOUNT, kScriptInstructionStep);

		lua_getglobal(theLua, "package");
		if (lua_istable(theLua, -1))
		{
			lua_getfield(theLua, -1, "path");
			const char* anOldPath = lua_tostring(theLua, -1);
			std::string aPath = NormalizeLuaPath(gScriptDirectory) + "/?.lua;"
				+ NormalizeLuaPath(gScriptDirectory) + "/?/init.lua";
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
		lua_pushstring(theLua, NormalizeLuaPath(gScriptDirectory).c_str());
		lua_setfield(theLua, -2, "scripts_dir");

		const struct { const char* mName; lua_CFunction mFunction; } aFunctions[] = {
			{ "get_version", &LuaGetVersion },
			{ "app", &LuaGetApp },
			{ "board", &LuaGetBoard },
			{ "player", &LuaGetPlayer },
			{ "list_scripts", &LuaListScripts },
			{ "seed_packet_count", &LuaGetSeedPacketCount },
			{ "seed_packet", &LuaGetSeedPacket },
			{ "plants", &LuaGetPlants },
			{ "zombies", &LuaGetZombies },
			{ "use_seed", &LuaUseSeed },
			{ "can_plant", &LuaCanPlant },
			{ "collect_drops", &LuaCollectDrops },
			{ "reload", &LuaRequestReload },
			{ "log", &LuaLog },
		};
		for (const auto& aFunction : aFunctions)
		{
			lua_pushcfunction(theLua, aFunction.mFunction);
			lua_setfield(theLua, -2, aFunction.mName);
		}
		lua_setglobal(theLua, "pvz");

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
	}

	bool ReadScriptFile(std::string& theCode)
	{
		std::ifstream aFile(gScriptPath, std::ios::binary);
		if (!aFile)
			return false;
		theCode.assign(std::istreambuf_iterator<char>(aFile), std::istreambuf_iterator<char>());
		return true;
	}

	bool ReloadScript()
	{
		std::string aCode;
		std::error_code anError;
		const bool anExists = std::filesystem::is_regular_file(gScriptPath, anError);
		if (!anExists)
		{
			if (gLua != nullptr)
			{
				PvzpLogLn("[lua] script removed: {}", Sexy::PathToU8(gScriptPath));
				UnloadLuaState(gLua);
				gLua = nullptr;
			}
			gScriptExists = false;
			gScriptStampValid = true;
			gScriptError = false;
			return false;
		}

		gScriptExists = true;
		gScriptSize = std::filesystem::file_size(gScriptPath, anError);
		gScriptWriteTime = std::filesystem::last_write_time(gScriptPath, anError);
		gScriptStampValid = true;

		if (!ReadScriptFile(aCode))
		{
			PvzpLogLn("[lua] failed to read script: {}", Sexy::PathToU8(gScriptPath));
			return false;
		}

		lua_State* aNewLua = luaL_newstate();
		if (aNewLua == nullptr)
		{
			PvzpLogLn("[lua] failed to allocate Lua state");
			return false;
		}
		SetupLuaState(aNewLua);

		ArmInstructionBudget();
		if (luaL_loadbufferx(aNewLua, aCode.data(), aCode.size(), "@autoplay.lua", "t") != LUA_OK)
		{
			SetLuaError("load", aNewLua);
			lua_close(aNewLua);
			return false;
		}
		if (lua_pcall(aNewLua, 0, 0, 0) != LUA_OK)
		{
			SetLuaError("load", aNewLua);
			lua_close(aNewLua);
			return false;
		}
		gInstructionBudget = 0;
		if (!CallLuaFunction(aNewLua, "on_load", false))
		{
			lua_close(aNewLua);
			return false;
		}

		lua_State* anOldLua = gLua;
		gLua = aNewLua;
		gScriptError = false;
		gReloadRequested = false;
		gNextTickMs = 0;
		gLastTickMs = 0;
		if (anOldLua != nullptr)
			UnloadLuaState(anOldLua);
		PvzpLogLn("[lua] loaded {}", Sexy::PathToU8(gScriptPath));
		return true;
	}

	bool ReadScriptStamp(bool& theExists, std::filesystem::file_time_type& theWriteTime, uintmax_t& theSize)
	{
		std::error_code anError;
		theExists = std::filesystem::is_regular_file(gScriptPath, anError);
		if (!theExists)
			return true;
		theWriteTime = std::filesystem::last_write_time(gScriptPath, anError);
		if (anError)
			return false;
		theSize = std::filesystem::file_size(gScriptPath, anError);
		return !anError;
	}

	void CheckReload(bool theForce)
	{
		const uint64_t aNow = NowMs();
		if (!theForce && !gReloadCheckScheduled && aNow < gNextReloadCheckMs)
			return;
		gReloadCheckScheduled = false;
		gNextReloadCheckMs = aNow + kScriptReloadCheckMs;

		bool anExists = false;
		std::filesystem::file_time_type aWriteTime{};
		uintmax_t aSize = 0;
		if (!ReadScriptStamp(anExists, aWriteTime, aSize))
			return;

		const bool aChanged = !gScriptStampValid || anExists != gScriptExists
			|| (anExists && (aWriteTime != gScriptWriteTime || aSize != gScriptSize));
		if (!theForce && !aChanged && !gReloadRequested)
			return;

		if (!theForce && gReloadRequested)
			gReloadRequested = false;
		gScriptStampValid = true;
		gScriptExists = anExists;
		if (anExists)
		{
			gScriptWriteTime = aWriteTime;
			gScriptSize = aSize;
		}
		ReloadScript();
	}

	void TickInternal()
	{
		if (gShuttingDown || !gVmEnabled || gScriptsUnloaded)
			return;

		const uint64_t aNow = NowMs();
		CheckReload(false);
		if (gLua == nullptr || gScriptError)
			return;

		if (gNextTickMs == 0)
			gNextTickMs = aNow;
		if (aNow < gNextTickMs)
			return;

		double aDeltaMs = 0.0;
		if (gLastTickMs != 0)
			aDeltaMs = static_cast<double>(aNow - gLastTickMs);
		gLastTickMs = aNow;
		gNextTickMs = aNow + kScriptTickIntervalMs;

		if (!CallLuaFunction(gLua, "on_tick", true, true, aDeltaMs))
			gScriptError = true;
		if (gReloadRequested)
			gReloadCheckScheduled = true;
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

		if (ImGui::Button("Unload all scripts"))
		{
			PvzpLuaScriptHost::UnloadAllScripts();
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload all scripts"))
		{
			PvzpLuaScriptHost::ReloadAllScripts();
		}
		ImGui::Separator();

		if (ImGui::BeginTabBar("LuaScriptTabs"))
		{
			if (ImGui::BeginTabItem("main"))
			{
				ImGui::TextUnformatted("Lua 5.4 script host");
				if (gScriptsUnloaded)
					ImGui::TextUnformatted("All scripts are unloaded.");
				else if (gLua == nullptr && gScriptError)
					ImGui::TextUnformatted("Script failed to load. Use Reload all scripts.");
				else if (gLua == nullptr)
					ImGui::TextUnformatted("No script loaded.");
				else
					ImGui::TextUnformatted("Script loaded.");

				if (!gScriptPath.empty())
				{
					ImGui::Separator();
					const std::string aDirectory = Sexy::PathToU8(gScriptPath.parent_path());
					ImGui::TextWrapped("Scripts directory: %s", aDirectory.c_str());
					ImGui::TextUnformatted("Use the buttons above to unload or reload every script.");
				}
				ImGui::EndTabItem();
			}

			if (gLua != nullptr && !gScriptError)
			{
				const std::string aTabName = Sexy::PathToU8(gScriptPath.stem());
				if (ImGui::BeginTabItem(aTabName.c_str()))
				{
					if (!CallLuaFunction(gLua, "on_imgui", false))
						gScriptError = true;
					ImGui::EndTabItem();
				}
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
		if (gScriptPath.empty() == false)
			return;
		if (GetApp() == nullptr)
			return;

		gScriptDirectory = Sexy::PathFromU8(Sexy::GetAppDataPath("scripts"));
		gScriptPath = gScriptDirectory / "autoplay.lua";
		std::error_code anError;
		std::filesystem::create_directories(gScriptDirectory, anError);
		PvzpLogLn("[lua] scripts directory: {}", Sexy::PathToU8(gScriptDirectory));
		PvzpLogLn("[lua] script file: {}", Sexy::PathToU8(gScriptPath));
		PvzpImGuiHost::Initialize();
		if (!PvzpImGuiHost::IsInitialized())
			PvzpLogLn("[lua] ImGui initialization failed; on_imgui is disabled");

		CheckReload(true);
	}

	void Tick()
	{
		if (!gVmEnabled)
		{
			// Keep the host's ImGui frame alive with an empty draw list so a
			// previously submitted Lua manager window disappears immediately.
			if (PvzpImGuiHost::IsInitialized())
			{
				PvzpImGuiHost::NewFrame();
				PvzpImGuiHost::Render();
			}
			return;
		}

		TickInternal();
		if (!PvzpImGuiHost::IsInitialized())
			return;
		PvzpImGuiHost::NewFrame();
		DrawManagerWindow();
		PvzpImGuiHost::Render();
	}

	void Shutdown()
	{
		gShuttingDown = true;
		if (gLua != nullptr)
		{
			UnloadLuaState(gLua);
			gLua = nullptr;
		}
		gScriptError = false;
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
		gReloadRequested = false;
		gReloadCheckScheduled = true;
		gScriptStampValid = false;
		gScriptError = false;
		gNextTickMs = 0;
		gLastTickMs = 0;
		gScriptsUnloaded = false;

		if (!theEnabled)
		{
			if (gLua != nullptr)
			{
				UnloadLuaState(gLua);
				gLua = nullptr;
			}
			PvzpLogLn("[lua] VM disabled");
			return;
		}

		PvzpLogLn("[lua] VM enabled");
		CheckReload(true);
	}

	void UnloadAllScripts()
	{
		if (!gVmEnabled || gScriptsUnloaded)
			return;

		if (gLua != nullptr)
		{
			UnloadLuaState(gLua);
			gLua = nullptr;
		}
		gScriptsUnloaded = true;
		gScriptError = false;
		gReloadRequested = false;
		gNextTickMs = 0;
		gLastTickMs = 0;
		PvzpLogLn("[lua] all scripts unloaded");
	}

	void ReloadAllScripts()
	{
		if (!gVmEnabled)
			return;

		gScriptsUnloaded = false;
		gScriptStampValid = false;
		gScriptError = false;
		gReloadRequested = false;
		gNextTickMs = 0;
		gLastTickMs = 0;
		PvzpLogLn("[lua] reloading all scripts");
		CheckReload(true);
	}
}
