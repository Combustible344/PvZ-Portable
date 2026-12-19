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

#include <cctype>
#include <cstdlib>
#include <memory>
#include <string>

#include "SexyAppBase.h"
#include "graphics/RenderBackend.h"
#include "graphics/RenderBootstrap.h"
#include "graphics/RenderInterface.h"
#include "graphics/backends/opengl/GLBackend.h"
#include "misc/Log.h"
#include "platform/Platform.h"

using namespace Sexy;

namespace
{

RenderBackendKind GetConfiguredRenderBackendKind()
{
	const char* aValue = std::getenv("PVZP_RENDER_BACKEND");
	if (aValue == nullptr || *aValue == '\0')
		return RenderBackendKind::Auto;

	std::string aLower;
	for (const char* p = aValue; *p != '\0'; p++)
		aLower.push_back((char)std::tolower((unsigned char)*p));

	if (aLower == "auto")
		return RenderBackendKind::Auto;
	if (aLower == "vulkan" || aLower == "vk")
		return RenderBackendKind::Vulkan;
	if (aLower == "opengl" || aLower == "gl")
		return RenderBackendKind::OpenGL;
	if (aLower == "d3d11" || aLower == "dx11" || aLower == "direct3d11")
		return RenderBackendKind::Direct3D11;

	LogInfoLn("Unknown PVZP_RENDER_BACKEND='{}', using auto", aValue);
	return RenderBackendKind::Auto;
}

PlatformWindowDesc MakeWindowDesc(SexyAppBase* theApp)
{
	PlatformWindowDesc aDesc;
	aDesc.title = theApp->mTitle;
	aDesc.width = theApp->mWidth;
	aDesc.height = theApp->mHeight;
	aDesc.fullscreen = !theApp->mIsWindowed;
	aDesc.resizable = true;
	aDesc.highPixelDensity = true;
	return aDesc;
}

bool TryInitializeBackend(SexyAppBase* theApp, RenderBackendKind theKind)
{
	PlatformBackend* aPlatform = GetPlatform();
	if (!aPlatform->CreateWindow(MakeWindowDesc(theApp)))
		return false;

	theApp->mRenderInterface = std::make_unique<RenderInterface>(theApp, theKind);
	if (theApp->InitRenderInterface())
		return true;

	theApp->mRenderInterface.reset();
	aPlatform->DestroyWindow();
	return false;
}

} // namespace

bool Sexy::InitializeRenderPlatform(SexyAppBase* theApp)
{
	if (GetPlatform() == nullptr)
		return false;

	const RenderBackendKind aWanted = GetConfiguredRenderBackendKind();
	bool aCreated = false;

#ifdef PVZP_HAVE_VULKAN
	if (aWanted == RenderBackendKind::Vulkan || aWanted == RenderBackendKind::Auto)
	{
		aCreated = TryInitializeBackend(theApp, RenderBackendKind::Vulkan);
		if (aCreated)
		{
			LogInfoLn("Using render backend: {}", theApp->mRenderInterface->GetBackendName());
		}
		else
		{
			LogInfoLn("Vulkan renderer could not be initialized; trying the next renderer");
			if (aWanted == RenderBackendKind::Vulkan)
			{
				LogErrorLn("Vulkan renderer was requested but could not be initialized");
				return false;
			}
		}
	}
#else
	if (aWanted == RenderBackendKind::Vulkan)
	{
		LogErrorLn("Vulkan renderer was requested but this build has no Vulkan backend");
		return false;
	}
#endif

#ifdef PVZP_HAVE_D3D11
	if (!aCreated && (aWanted == RenderBackendKind::Direct3D11 || aWanted == RenderBackendKind::Auto))
	{
		aCreated = TryInitializeBackend(theApp, RenderBackendKind::Direct3D11);
		if (aCreated)
		{
			LogInfoLn("Using render backend: {}", theApp->mRenderInterface->GetBackendName());
		}
		else
		{
			LogInfoLn("Direct3D 11 renderer could not be initialized; trying the next renderer");
			if (aWanted == RenderBackendKind::Direct3D11)
			{
				LogErrorLn("Direct3D 11 renderer was requested but could not be initialized");
				return false;
			}
		}
	}
#else
	if (aWanted == RenderBackendKind::Direct3D11)
	{
		LogErrorLn("Direct3D 11 renderer was requested but this build has no Direct3D 11 backend");
		return false;
	}
#endif

	if (!aCreated)
	{
		if (!GetPlatform()->CreateWindow(MakeWindowDesc(theApp)))
		{
			LogErrorLn("Failed to create the OpenGL window");
			return false;
		}

		if (!GetPlatform()->CreateOpenGLContext())
		{
			LogErrorLn("Failed to create the OpenGL context");
			GetPlatform()->DestroyWindow();
			return false;
		}

		// WGL provides a desktop OpenGL compatibility context; EGL/Android uses OpenGL ES.
		SetDesktopGLFallback(GetPlatform()->GetCapabilities().desktopOpenGLContext);
		theApp->mRenderInterface = std::make_unique<RenderInterface>(theApp, RenderBackendKind::OpenGL);
		if (!theApp->InitRenderInterface())
		{
			theApp->mRenderInterface.reset();
			GetPlatform()->DestroyOpenGLContext();
			GetPlatform()->DestroyWindow();
			return false;
		}
		LogInfoLn("Using render backend: {}", theApp->mRenderInterface->GetBackendName());
		aCreated = true;
	}

	return aCreated;
}
