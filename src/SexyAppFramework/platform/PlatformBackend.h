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

#ifndef PVZP_SEXYAPPFRAMEWORK_PLATFORM_PLATFORMBACKEND_H
#define PVZP_SEXYAPPFRAMEWORK_PLATFORM_PLATFORMBACKEND_H

#include <cstdint>
#include <string>

#include "misc/KeyCodes.h"
#include "platform/Gamepad.h"

#ifdef CreateWindow
#undef CreateWindow
#endif

namespace Sexy
{

class SoundManager;
class MusicInterface;

enum class PlatformBackendKind
{
	Auto,
	Win32,
	Android,
};

struct PlatformCapabilities
{
	bool windowedModeSupported = true;
	bool pausesOnFocusLost = false;
	bool desktopOpenGLContext = false;
	bool softwareFocusOverlay = false; // draw focus-frame corners; no native pointer feedback needed
};

enum class PlatformEventType
{
	Quit,
	CloseRequested,
	WindowResized,
	WindowPixelSizeChanged,
	WindowSurfaceRecreated,
	WindowMinimized,
	WindowRestored,
	WindowExposed,
	WindowFocusGained,
	WindowFocusLost,
	MouseEnter,
	MouseLeave,
	MouseMove,
	MouseButtonDown,
	MouseButtonUp,
	MouseWheel,
	KeyDown,
	KeyUp,
	TextInput,
	EnterBackground,
	EnterForeground,
};

enum class PlatformMouseButton
{
	Left,
	Right,
	Middle,
};

enum PlatformKeyModifier : uint32_t
{
	PLATFORM_KEYMOD_SHIFT = 1u << 0,
	PLATFORM_KEYMOD_CTRL = 1u << 1,
	PLATFORM_KEYMOD_ALT = 1u << 2,
	PLATFORM_KEYMOD_GUI = 1u << 3,
};

struct PlatformEvent
{
	PlatformEventType type = PlatformEventType::Quit;
	int x = 0;
	int y = 0;
	int delta = 0;
	PlatformMouseButton button = PlatformMouseButton::Left;
	int clicks = 0;
	KeyCode key = KEYCODE_UNKNOWN;
	uint32_t nativeKey = 0;
	uint32_t modifiers = 0;
	bool repeat = false;
	std::string text;
};

struct PlatformWindowDesc
{
	std::string title;
	int width = 0;
	int height = 0;
	bool fullscreen = false;
	bool resizable = true;
	bool highPixelDensity = true;
};

class PlatformBackend
{
public:
	virtual ~PlatformBackend() = default;

	virtual PlatformBackendKind GetKind() const = 0;
	virtual const char* GetName() const = 0;
	virtual PlatformCapabilities GetCapabilities() const = 0;
	virtual bool Init() = 0;
	virtual void Shutdown() = 0;

	// Timing.
	virtual uint64_t GetTicksMs() = 0;
	virtual int64_t GetPerformanceCounter() = 0;
	virtual int64_t GetPerformanceFrequency() = 0;
	virtual void SleepMs(uint32_t theMilliseconds) = 0;

	// Window and events.
	virtual bool CreateWindow(const PlatformWindowDesc& theDesc) = 0;
	virtual void DestroyWindow() = 0;
	virtual bool HasWindow() const = 0;
	virtual void SetWindowTitle(const std::string& theTitle) = 0;
	virtual void SetWindowFullscreen(bool theFullscreen) = 0;
	virtual bool IsWindowFullscreen() const = 0;
	virtual bool IsWindowFocused() const = 0;
	virtual void GetWindowSize(int& theWidth, int& theHeight) = 0;
	virtual void GetDrawableSize(int& theWidth, int& theHeight) = 0;
	virtual void* GetNativeWindowHandle() = 0;
	virtual bool PollEvent(PlatformEvent& theEvent) = 0;
	virtual bool HasPendingEvents() = 0;

	// Connected gamepads only. Fill up to theCapacity normalized snapshots and
	// return the number written. Polling once per frame is expected; hotplug
	// transitions are derived by the platform-independent GamepadManager.
	virtual uint32_t PollGamepads(GamepadState* theStates, uint32_t theCapacity) = 0;

	// Text input / IME.
	virtual bool IsTextInputActive() const = 0;
	virtual void StartTextInput() = 0;
	virtual void StopTextInput() = 0;
	virtual void SetTextInputArea(int theX, int theY, int theWidth, int theHeight) = 0;

	// Cursors: handles are owned by the platform backend.
	virtual void* CreateSystemCursor(int theCursorNum) = 0;
	virtual void* CreateCursorFromPixels(const uint32_t* theBits, int theWidth, int theHeight) = 0;
	virtual void DestroyCursor(void* theCursor) = 0;
	virtual void SetCursor(void* theCursor) = 0;
	virtual void SetCursorVisible(bool theVisible) = 0;
	// Move the native pointer to window-client coordinates (desktop targets).
	// Used only to keep the visible cursor aligned with a virtual gamepad pointer.
	virtual void SetCursorPosition(int theX, int theY) = 0;

	// Clipboard, dialogs and per-user paths.
	virtual void SetClipboardText(const std::string& theText) = 0;
	virtual std::string GetClipboardText() = 0;
	virtual void ShowMessageBox(const std::string& theTitle, const std::string& theText) = 0;
	virtual std::string GetBasePath() = 0;
	virtual std::string GetPrefPath(const std::string& theOrganization, const std::string& theApplication) = 0;

	// Native graphics context/surface hooks used by RenderBootstrap and render backends.
	virtual bool CreateOpenGLContext() = 0;
	virtual void DestroyOpenGLContext() = 0;
	virtual void SwapOpenGLBuffers() = 0;
	virtual void* GetOpenGLProcAddress(const char* theName) = 0;

	virtual bool LoadVulkanLoader() = 0;
	virtual void UnloadVulkanLoader() = 0;
	virtual void* GetVulkanGetInstanceProcAddr() = 0;
	virtual const char* const* GetVulkanInstanceExtensions(uint32_t* theCount) = 0;
	virtual bool CreateVulkanSurface(void* theInstance, uint64_t& theSurface) = 0;
	virtual void DestroyVulkanSurface(void* theInstance, uint64_t theSurface) = 0;

	// Platform audio implementations.
	virtual SoundManager* CreateSoundManager() = 0;
	virtual MusicInterface* CreateMusicInterface(SoundManager* theSoundManager) = 0;

	// Pause/resume active audio output (used by demo playback pause).
	virtual void SetAudioPaused(bool thePaused) = 0;
};

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_PLATFORMBACKEND_H
