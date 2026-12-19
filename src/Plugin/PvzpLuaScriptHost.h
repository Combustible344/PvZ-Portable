#ifndef PVZP_LUA_SCRIPT_HOST_H
#define PVZP_LUA_SCRIPT_HOST_H

namespace PvzpLuaScriptHost
{
	// Called after LawnApp::Init(). Creates the writable scripts directory and
	// loads <app data>/scripts/autoplay.lua if present. The script is reloaded
	// automatically when the file changes.
	void Initialize();
	void Tick();
	void Shutdown();

	// Stops the Lua VM completely (closes the Lua state and all Lua-created
	// ImGui windows). Enabling again recreates the VM and reloads the script.
	bool IsVmEnabled();
	void SetVmEnabled(bool theEnabled);

	// Unloads the script state while keeping the Lua manager window available.
	void UnloadAllScripts();
	void ReloadAllScripts();
}

#endif
