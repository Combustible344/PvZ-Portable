#ifndef PVZP_LUA_REFLECTION_H
#define PVZP_LUA_REFLECTION_H

struct lua_State;

namespace PvzpLuaReflection
{
	// Adds the pvz.reflect table and its object metatable to one script state.
	// Metadata is generated at development time by tools/gen_lua_reflection.py.
	void Install(lua_State* theLua);
}

#endif
