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

#include "graphics/RenderBackend.h"
#include "graphics/backends/opengl/GLBackend.h"

#ifdef PVZP_HAVE_VULKAN
#include "graphics/backends/vulkan/VulkanBackend.h"
#endif
#ifdef PVZP_HAVE_D3D11
#include "graphics/backends/d3d11/D3D11Backend.h"
#endif

using namespace Sexy;

bool Sexy::IsRenderBackendAvailable(RenderBackendKind theKind)
{
	switch (theKind)
	{
	case RenderBackendKind::OpenGL:
		return true;
	case RenderBackendKind::Vulkan:
#ifdef PVZP_HAVE_VULKAN
		return true;
#else
		return false;
#endif
	case RenderBackendKind::Direct3D11:
#ifdef PVZP_HAVE_D3D11
		return true;
#else
		return false;
#endif
	case RenderBackendKind::Auto:
	default:
		return true;
	}
}

const char* Sexy::GetRenderBackendKindName(RenderBackendKind theKind)
{
	switch (theKind)
	{
	case RenderBackendKind::OpenGL: return "opengl";
	case RenderBackendKind::Vulkan: return "vulkan";
	case RenderBackendKind::Direct3D11: return "d3d11";
	case RenderBackendKind::Auto: return "auto";
	}
	return "unknown";
}

std::unique_ptr<RenderBackend> Sexy::CreateRenderBackend(RenderBackendKind theKind, SexyAppBase* theApp)
{
	if (theKind == RenderBackendKind::Auto)
	{
		if (IsRenderBackendAvailable(RenderBackendKind::Vulkan))
			theKind = RenderBackendKind::Vulkan;
		else if (IsRenderBackendAvailable(RenderBackendKind::Direct3D11))
			theKind = RenderBackendKind::Direct3D11;
		else
			theKind = RenderBackendKind::OpenGL;
	}

	switch (theKind)
	{
	case RenderBackendKind::OpenGL:
		return std::make_unique<GLBackend>(theApp);
	case RenderBackendKind::Vulkan:
#ifdef PVZP_HAVE_VULKAN
		return std::make_unique<VulkanBackend>(theApp);
#else
		return nullptr;
#endif
	case RenderBackendKind::Direct3D11:
#ifdef PVZP_HAVE_D3D11
		return std::make_unique<D3D11Backend>(theApp);
#else
		return nullptr;
#endif
	case RenderBackendKind::Auto:
	default:
		return nullptr;
	}
}
