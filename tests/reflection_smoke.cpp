#include "lua.hpp"
#include "Plugin/PvzpLuaReflection.h"
#include "SexyAppFramework/graphics/Color.h"
#include "SexyAppFramework/misc/Rect.h"
#include "Lawn/System/TypingCheck.h"

#include <cstdint>
#include <cstdio>
#include <string>

static bool run(lua_State* theLua, const std::string& theCode)
{
	if (luaL_loadbuffer(theLua, theCode.data(), theCode.size(), "reflection_smoke") != LUA_OK
		|| lua_pcall(theLua, 0, 0, 0) != LUA_OK)
	{
		std::fprintf(stderr, "Lua failure: %s\n", lua_tostring(theLua, -1));
		lua_pop(theLua, 1);
		return false;
	}
	return true;
}

int main()
{
	lua_State* aLua = luaL_newstate();
	luaL_openlibs(aLua);
	lua_newtable(aLua);
	lua_setglobal(aLua, "pvz");
	PvzpLuaReflection::Install(aLua);

	Sexy::Color aColor(10, 20, 30, 40);
	const auto anAddress = reinterpret_cast<std::uintptr_t>(&aColor);
	Sexy::Rect aRect(1, 2, 3, 4);
	const auto aRectAddress = reinterpret_cast<std::uintptr_t>(&aRect);
	TypingCheck aTyping("abc");
	const auto aTypingAddress = reinterpret_cast<std::uintptr_t>(&aTyping);
	char aCode[4096];
	std::snprintf(aCode, sizeof(aCode),
		"local R = pvz.reflect\n"
		"local names = R.class_names()\n"
		"assert(type(names) == 'table' and #names > 100)\n"
		"local ci = R.class_info('Sexy::Color')\n"
		"assert(ci and ci.name == 'Sexy::Color')\n"
		"local f, m = {}, {}\n"
		"for _, v in ipairs(ci.fields) do f[v.name] = v end\n"
		"for _, v in ipairs(ci.methods) do m[v.name] = v end\n"
		"assert(f.mRed and f.mGreen and f.mBlue and f.mAlpha)\n"
		"assert(m.GetRed and string.find(m.GetRed.signatures, 'int32_t GetRed()', 1, true))\n"
		"assert(m.ToInt and string.find(m.ToInt.signatures, 'uint32_t ToInt()', 1, true))\n"
		"local unknown, unknownErr = R.from_address(%llu, 'Sexy::NoSuchClass')\n"
		"assert(unknown == nil and type(unknownErr) == 'string')\n"
		"local o = R.from_address(%llu, 'Sexy::Color')\n"
		"assert(type(o) == 'userdata' and R.class_of(o) == 'Sexy::Color')\n"
		"assert(R.address(o) == %llu)\n"
		"assert(o.mRed == 10 and o.mGreen == 20 and o.mBlue == 30 and o.mAlpha == 40)\n"
		"assert(type(o.GetRed) == 'function' and o:GetRed() == 10)\n"
		"assert(o:ToInt() == 0x280A141E)\n"
		"o.mGreen = 99\n"
		"assert(o.mGreen == 99 and R.get(o, 'mGreen') == 99)\n"
		"assert(R.set(o, 'mAlpha', 77) == true and o.mAlpha == 77)\n"
		"local missing, missingErr = R.get(o, 'mMissing')\n"
		"assert(missing == nil and type(missingErr) == 'string')\n"
		"local okBadSet, badSetErr = pcall(function() o.mMissing = 1 end)\n"
		"assert(not okBadSet and type(badSetErr) == 'string')\n"
		"local okBadValue, badValueErr = pcall(function() R.set(o, 'mBlue', 'not-an-integer') end)\n"
		"assert(not okBadValue and type(badValueErr) == 'string')\n"
		"local rectInfo = R.class_info('Sexy::Rect')\n"
		"assert(rectInfo and rectInfo.name == 'Sexy::Rect')\n"
		"local foundWidth = false\n"
		"for _, v in ipairs(rectInfo.fields) do if v.name == 'mWidth' and v.writable then foundWidth = true end end\n"
		"assert(foundWidth)\n"
		"local rect = R.from_address(%llu, 'Sexy::Rect')\n"
		"assert(rect.mX == 1 and rect.mY == 2 and rect.mWidth == 3 and rect.mHeight == 4)\n"
		"rect.mWidth = 44\n"
		"assert(rect.mWidth == 44)\n"
		"local typing = R.from_address(%llu, 'TypingCheck')\n"
		"assert(type(typing:Check()) == 'boolean')\n"
		"assert(type(typing:Check(65)) == 'boolean')\n",
		static_cast<unsigned long long>(anAddress), static_cast<unsigned long long>(anAddress),
		static_cast<unsigned long long>(anAddress), static_cast<unsigned long long>(aRectAddress),
		static_cast<unsigned long long>(aTypingAddress));
	bool aOk = run(aLua, aCode);
	if (aOk)
	{
		// Setting mBlue from a wrong Lua type must raise; confirm the earlier
		// successful mutations reached the live C++ object.
		aOk = aColor.mGreen == 99 && aColor.mAlpha == 77 && aColor.mRed == 10 && aColor.mBlue == 30
			&& aRect.mWidth == 44;
		if (!aOk)
			std::fprintf(stderr, "C++ object fields were not updated as expected\n");
	}
	lua_close(aLua);
	std::printf(aOk ? "reflection_smoke: OK\n" : "reflection_smoke: FAILED\n");
	return aOk ? 0 : 1;
}
