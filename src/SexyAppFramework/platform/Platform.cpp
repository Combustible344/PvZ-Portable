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

#include "platform/Platform.h"

#include <memory>

#include "misc/Log.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#ifdef CreateWindow
#undef CreateWindow
#endif
#include "platform/win32/Win32Platform.h"
#elif defined(__ANDROID__)
#include <android/log.h>
#include "platform/android/AndroidPlatform.h"
#endif

namespace Sexy
{

namespace
{

std::unique_ptr<PlatformBackend> gPlatform;

} // namespace

PlatformBackend* CreatePlatformBackend(PlatformBackendKind theKind)
{
#ifdef _WIN32
	if (theKind == PlatformBackendKind::Auto || theKind == PlatformBackendKind::Win32)
		return new Win32PlatformBackend();
#elif defined(__ANDROID__)
	if (theKind == PlatformBackendKind::Auto || theKind == PlatformBackendKind::Android)
		return new AndroidPlatformBackend();
#endif
	(void)theKind;
	return nullptr;
}

bool InitializePlatform(PlatformBackendKind theKind)
{
	if (gPlatform != nullptr)
		return true;

	std::unique_ptr<PlatformBackend> aBackend(CreatePlatformBackend(theKind));
	if (aBackend == nullptr)
	{
		LogErrorLn("No platform backend is available");
		return false;
	}
	if (!aBackend->Init())
	{
		LogErrorLn("Failed to initialize the platform backend");
		return false;
	}

	gPlatform = std::move(aBackend);
	LogInfoLn("Using platform backend: {}", gPlatform->GetName());
	return true;
}

void ShutdownPlatform()
{
	if (gPlatform != nullptr)
	{
		gPlatform->Shutdown();
		gPlatform.reset();
	}
}

PlatformBackend* GetPlatform()
{
	return gPlatform.get();
}

void PlatformWriteDebugOutput(std::string_view theText)
{
#ifdef _WIN32
	std::string aLine(theText);
	aLine.push_back('\n');
	OutputDebugStringA(aLine.c_str());
#elif defined(__ANDROID__)
	__android_log_print(ANDROID_LOG_INFO, "PvZPortable", "%.*s",
		static_cast<int>(theText.size()), theText.data());
#else
	(void)theText;
#endif
}

void PlatformNotifyGameReady()
{
#ifdef __ANDROID__
	NotifyAndroidGameReady();
#endif
}

} // namespace Sexy
