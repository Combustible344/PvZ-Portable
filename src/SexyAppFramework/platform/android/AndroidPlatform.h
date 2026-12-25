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

#ifndef PVZP_SEXYAPPFRAMEWORK_PLATFORM_ANDROID_ANDROIDPLATFORM_H
#define PVZP_SEXYAPPFRAMEWORK_PLATFORM_ANDROID_ANDROIDPLATFORM_H

#include "platform/PlatformBackend.h"

#include <memory>

struct android_app;

namespace Sexy
{

void SetAndroidApp(android_app* theApp);
void NotifyAndroidGameReady();

class AndroidPlatformBackend : public PlatformBackend
{
public:
	AndroidPlatformBackend();
	~AndroidPlatformBackend() override;

	AndroidPlatformBackend(const AndroidPlatformBackend&) = delete;
	AndroidPlatformBackend& operator=(const AndroidPlatformBackend&) = delete;

	PlatformBackendKind GetKind() const override;
	const char* GetName() const override;
	PlatformCapabilities GetCapabilities() const override;
	bool Init() override;
	void Shutdown() override;

	uint64_t GetTicksMs() override;
	int64_t GetPerformanceCounter() override;
	int64_t GetPerformanceFrequency() override;
	void SleepMs(uint32_t theMilliseconds) override;

	bool CreateWindow(const PlatformWindowDesc& theDesc) override;
	void DestroyWindow() override;
	bool HasWindow() const override;
	void SetWindowTitle(const std::string& theTitle) override;
	void SetWindowFullscreen(bool theFullscreen) override;
	bool IsWindowFullscreen() const override;
	bool IsWindowFocused() const override;
	void GetWindowSize(int& theWidth, int& theHeight) override;
	void GetDrawableSize(int& theWidth, int& theHeight) override;
	void* GetNativeWindowHandle() override;
	bool PollEvent(PlatformEvent& theEvent) override;
	bool HasPendingEvents() override;
	uint32_t PollGamepads(GamepadState* theStates, uint32_t theCapacity) override;

	bool IsTextInputActive() const override;
	void StartTextInput() override;
	void StopTextInput() override;
	void SetTextInputArea(int theX, int theY, int theWidth, int theHeight) override;

	void* CreateSystemCursor(int theCursorNum) override;
	void* CreateCursorFromPixels(const uint32_t* theBits, int theWidth, int theHeight) override;
	void DestroyCursor(void* theCursor) override;
	void SetCursor(void* theCursor) override;
	void SetCursorVisible(bool theVisible) override;
	void SetCursorPosition(int theX, int theY) override;

	void SetClipboardText(const std::string& theText) override;
	std::string GetClipboardText() override;
	void ShowMessageBox(const std::string& theTitle, const std::string& theText) override;
	std::string GetBasePath() override;
	std::string GetPrefPath(const std::string& theOrganization, const std::string& theApplication) override;

	bool CreateOpenGLContext() override;
	void DestroyOpenGLContext() override;
	void SwapOpenGLBuffers() override;
	void* GetOpenGLProcAddress(const char* theName) override;

	bool LoadVulkanLoader() override;
	void UnloadVulkanLoader() override;
	void* GetVulkanGetInstanceProcAddr() override;
	const char* const* GetVulkanInstanceExtensions(uint32_t* theCount) override;
	bool CreateVulkanSurface(void* theInstance, uint64_t& theSurface) override;
	void DestroyVulkanSurface(void* theInstance, uint64_t theSurface) override;

	SoundManager* CreateSoundManager() override;
	MusicInterface* CreateMusicInterface(SoundManager* theSoundManager) override;
	void SetAudioPaused(bool thePaused) override;

	void HandleAndroidTextInput(const std::string& theText);
	void HandleAndroidKeyEvent(int32_t theKeyCode, int32_t theAction);

private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
};

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_ANDROID_ANDROIDPLATFORM_H
