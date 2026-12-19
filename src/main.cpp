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

#include "LawnApp.h"
#include "Plugin/PvzpLuaScriptHost.h"
#include "Resources.h"
#include "PvzpLib/PvzpStringFile.h"
#include "platform/Platform.h"
using namespace Sexy;

#ifdef __SWITCH__
#include <switch.h>
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#ifdef __ANDROID__
#include <android_native_app_glue.h>
#include "platform/android/AndroidPlatform.h"
#endif

static int RunPvzGame(int argc, char** argv)
{
#ifdef __SWITCH__
	consoleDebugInit(debugDevice_SVC);
#endif

	PvzpStringListSetColors(gLawnStringFormats, gLawnStringFormatCount);
	gExtractResourcesByName = Sexy::ExtractResourcesByName;
	if (!Sexy::InitializePlatform())
		return 1;
	gLawnApp = new LawnApp();
	gLawnApp->SetArgs(argc, argv);
	gLawnApp->Init();
	PvzpLuaScriptHost::Initialize();
	gLawnApp->Start();
#ifndef __EMSCRIPTEN__
	PvzpLuaScriptHost::Shutdown();
	gLawnApp->Shutdown();
	delete gLawnApp;
	gLawnApp = nullptr;
	Sexy::ShutdownPlatform();
#endif

	return 0;
}

#ifdef __ANDROID__

void android_main(struct android_app* state)
{
	Sexy::SetAndroidApp(state);
	RunPvzGame(0, nullptr);
	if (state != nullptr && state->activity != nullptr)
		ANativeActivity_finish(state->activity);
}

#else

int main(int argc, char** argv)
{
	return RunPvzGame(argc, argv);
}

#endif
