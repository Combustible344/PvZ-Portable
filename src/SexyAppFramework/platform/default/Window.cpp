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

#include <SDL3/SDL.h>

#include "SexyAppBase.h"
#include "graphics/RenderBootstrap.h"
#include "graphics/RenderInterface.h"
#include "graphics/RenderImage.h"
#include "widget/WidgetManager.h"
#include "misc/Log.h"

using namespace Sexy;

bool SexyAppBase::IsFullscreen() const
{
	return mWindow && (SDL_GetWindowFlags(mWindow.get()) & SDL_WINDOW_FULLSCREEN) != 0;
}

void SexyAppBase::SetFullscreen(bool theFullscreen)
{
	if (mWindow)
		SDL_SetWindowFullscreen(mWindow.get(), theFullscreen);
}

void SexyAppBase::MakeWindow()
{
	if (mWindow)
	{
		SetFullscreen(!mIsWindowed);
	}
	else
	{
		// For Wayland's icon support on the game window
		SDL_SetHint(SDL_HINT_APP_ID, "io.github.wszqkzqk.pvz-portable");

#if (defined(__ANDROID__) && !defined(__TERMUX__)) || defined(SDL_PLATFORM_IOS)
		SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif

		if (!SDL_Init(SDL_INIT_VIDEO))
		{
			Sexy::LogErrorLn("Failed to initialize SDL video: {}", SDL_GetError());
			return;
		}

		if (!InitializeRenderPlatform(this))
		{
			LogErrorLn("Failed to initialize the rendering window");
			return;
		}
	}

	if (mRenderInterface == nullptr)
		return;

	bool isActive = mActive;
	mActive = !!(SDL_GetWindowFlags(mWindow.get()) & SDL_WINDOW_INPUT_FOCUS);

	mPhysMinimized = false;
	if (mMinimized)
	{
		if (mMuteOnLostFocus)
			Unmute(true);

		mMinimized = false;
		isActive = mActive; // set this here so we don't call RehupFocus again.
		RehupFocus();
	}

	if (isActive != mActive)
		RehupFocus();

	ReInitImages();

	mWidgetManager->mImage = mRenderInterface->GetScreenImage();
	mWidgetManager->MarkAllDirty();

	mRenderInterface->UpdateViewport();
	mWidgetManager->Resize(mScreenBounds, mRenderInterface->mPresentationRect);
}
