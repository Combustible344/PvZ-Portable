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

#include "SexyAppBase.h"
#include "graphics/RenderBootstrap.h"
#include "graphics/RenderInterface.h"
#include "graphics/RenderImage.h"
#include "widget/WidgetManager.h"
#include "misc/Log.h"
#include "platform/Platform.h"

using namespace Sexy;

bool SexyAppBase::IsFullscreen() const
{
	return GetPlatform() != nullptr && GetPlatform()->IsWindowFullscreen();
}

void SexyAppBase::SetFullscreen(bool theFullscreen)
{
	if (GetPlatform() != nullptr)
		GetPlatform()->SetWindowFullscreen(theFullscreen);
}

void SexyAppBase::MakeWindow()
{
	if (GetPlatform() != nullptr && GetPlatform()->HasWindow())
	{
		SetFullscreen(!mIsWindowed);
	}
	else
	{
		if (!InitializeRenderPlatform(this))
		{
			LogErrorLn("Failed to initialize the rendering window");
			return;
		}
	}

	if (mRenderInterface == nullptr)
		return;

	bool isActive = mActive;
	mActive = GetPlatform() != nullptr && GetPlatform()->IsWindowFocused();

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
