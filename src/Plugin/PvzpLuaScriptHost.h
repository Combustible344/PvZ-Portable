#ifndef PVZP_LUA_SCRIPT_HOST_H
#define PVZP_LUA_SCRIPT_HOST_H

namespace PvzpLuaScriptHost
{
	// Called after LawnApp::Init(). Creates the writable scripts directory and
	// loads script folders under <app data>/scripts. Each folder needs main.lua
	// and script.json; changed files are reloaded automatically.
	void Initialize();
	void Tick();
	// Rebuilds the ImGui frame with the latest mouse state immediately before
	// the game draws, rather than waiting for the next script tick.
	void RenderImGui();
	void Shutdown();

	// Stops the Lua VM completely (closes every script state and the manager
	// window). Enabling again recreates the VM and reloads all scripts.
	bool IsVmEnabled();
	void SetVmEnabled(bool theEnabled);

	// Unloads the script state while keeping the Lua manager window available.
	void UnloadAllScripts();
	void ReloadAllScripts();

	// Called by Challenge when the Tree of Wisdom starts a new speech line.
	void NotifyTreeOfWisdomSpeech(int theTalkIndex, int theTreeSize);
}

#endif
