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

// This integration layer is compiled as an empty translation unit on the
// console/Web platform paths, which provide their own window/context creation.
#if !defined(__SWITCH__) && !defined(__EMSCRIPTEN__)

#include <SDL3/SDL.h>

#include <cctype>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>

#include "SexyAppBase.h"
#include "graphics/RenderBackend.h"
#include "graphics/RenderBootstrap.h"
#include "graphics/RenderInterface.h"
#include "graphics/backends/opengl/GLBackend.h"
#include "misc/Log.h"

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

}

bool Sexy::InitializeRenderPlatform(SexyAppBase* theApp)
{
	const RenderBackendKind aWanted = GetConfiguredRenderBackendKind();
	bool aCreated = false;

#ifdef PVZP_HAVE_VULKAN
	if (aWanted == RenderBackendKind::Vulkan || aWanted == RenderBackendKind::Auto)
	{
		SDL_WindowFlags vulkanFlags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE
			| SDL_WINDOW_HIGH_PIXEL_DENSITY | (!theApp->mIsWindowed ? SDL_WINDOW_FULLSCREEN : 0);
		SDLWindowPtr aVulkanWindow(SDL_CreateWindow(theApp->mTitle.c_str(), theApp->mWidth, theApp->mHeight, vulkanFlags), &SDL_DestroyWindow);

		if (aVulkanWindow)
		{
			theApp->mWindow = std::move(aVulkanWindow);
			theApp->mContext.reset();
			theApp->mRenderInterface = std::make_unique<RenderInterface>(theApp, RenderBackendKind::Vulkan);
			if (theApp->InitRenderInterface())
			{
				LogInfoLn("Using render backend: {}", theApp->mRenderInterface->GetBackendName());
				aCreated = true;
			}
			else
			{
				LogInfoLn("Vulkan renderer could not be initialized; trying the next renderer");
				theApp->mRenderInterface.reset();
				theApp->mWindow.reset();
			}
		}
		else
		{
			LogInfoLn("Failed to create Vulkan window: {}", SDL_GetError());
		}

		if (!aCreated && aWanted == RenderBackendKind::Vulkan)
		{
			LogErrorLn("Vulkan renderer was requested but could not be initialized");
			return false;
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
			SDL_WindowFlags aWindowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY
				| (!theApp->mIsWindowed ? SDL_WINDOW_FULLSCREEN : 0);
			SDLWindowPtr aWindow(SDL_CreateWindow(theApp->mTitle.c_str(), theApp->mWidth, theApp->mHeight, aWindowFlags), &SDL_DestroyWindow);

			if (aWindow)
			{
				theApp->mWindow = std::move(aWindow);
				theApp->mContext.reset();
				theApp->mRenderInterface = std::make_unique<RenderInterface>(theApp, RenderBackendKind::Direct3D11);
				if (theApp->InitRenderInterface())
				{
					LogInfoLn("Using render backend: {}", theApp->mRenderInterface->GetBackendName());
					aCreated = true;
				}
				else
				{
					LogInfoLn("Direct3D 11 renderer could not be initialized; trying the next renderer");
					theApp->mRenderInterface.reset();
					theApp->mWindow.reset();
				}
			}
			else
			{
				LogInfoLn("Failed to create the Direct3D 11 window: {}", SDL_GetError());
			}

			if (!aCreated && aWanted == RenderBackendKind::Direct3D11)
			{
				LogErrorLn("Direct3D 11 renderer was requested but could not be initialized");
				return false;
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
		SDL_WindowFlags winFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE
			| SDL_WINDOW_HIGH_PIXEL_DENSITY | (!theApp->mIsWindowed ? SDL_WINDOW_FULLSCREEN : 0);

		// Try OpenGL ES 2.0 first (Linux, most Windows drivers, ANGLE, etc.)
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);

		SDLWindowPtr window(SDL_CreateWindow(theApp->mTitle.c_str(), theApp->mWidth, theApp->mHeight, winFlags), &SDL_DestroyWindow);
		SDLGLContextPtr context(nullptr, &SDL_GL_DestroyContext);

		if (window)
			context.reset(SDL_GL_CreateContext(window.get()));

#if defined(__ANDROID__) || defined(SDL_PLATFORM_IOS)
		// EGL/EAGL surface may be transiently unavailable on mobile
		for (int retry = 0; !context && window && retry < 20; retry++)
		{
			SDL_Delay(100);
			SDL_PumpEvents();
			context.reset(SDL_GL_CreateContext(window.get()));
		}
		if (!context)
		{
			Sexy::LogErrorLn("Failed to create OpenGL ES context: {}", SDL_GetError());
			return false;
		}
#else
		// Fallback: desktop GL 2.1 compatibility (macOS, old Windows drivers, etc.)
		if (!context)
		{
			window.reset();

			SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);

			window.reset(SDL_CreateWindow(theApp->mTitle.c_str(), theApp->mWidth, theApp->mHeight, winFlags));

			if (window)
				context.reset(SDL_GL_CreateContext(window.get()));

			if (!context)
			{
				Sexy::LogErrorLn("Failed to create any OpenGL context: {}", SDL_GetError());
				return false;
			}

			SetDesktopGLFallback(true);
		}
#endif

		SDL_GL_SetSwapInterval(1);

		theApp->mWindow = std::move(window);
		theApp->mContext = std::move(context);
		theApp->mRenderInterface = std::make_unique<RenderInterface>(theApp, RenderBackendKind::OpenGL);
		if (!theApp->InitRenderInterface())
		{
			theApp->mRenderInterface.reset();
			theApp->mContext.reset();
			theApp->mWindow.reset();
			return false;
		}
		LogInfoLn("Using render backend: {}", theApp->mRenderInterface->GetBackendName());
	}

	return true;
}

#endif // !defined(__SWITCH__) && !defined(__EMSCRIPTEN__)
