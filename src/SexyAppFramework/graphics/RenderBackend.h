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

#ifndef PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERBACKEND_H
#define PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERBACKEND_H

#include "graphics/RenderTypes.h"

#include <memory>

namespace Sexy
{

class SexyAppBase;

// Internal packed texture layouts used by the render front end and backends.
// Gameplay/resource code never sees this enum; it uses the typed Image hint API.
enum PixelFormat
{
	PixelFormat_Unknown				=			0x0000,
	PixelFormat_A8R8G8B8			=			0x0001,		// four tightly packed 8-bit channels: R, G, B, A
	PixelFormat_A4R4G4B4			=			0x0002,		// 16-bit PACK16 value, R in bits 12..15, A in bits 0..3
	PixelFormat_R5G6B5				=			0x0004,		// 16-bit PACK16 value, R in bits 11..15, B in bits 0..4
	PixelFormat_Palette8			=			0x0008		// expanded to RGBA8 by the render front end
};

/*
 * Low-level graphics API boundary.
 *
 * RenderInterface owns all game-facing drawing semantics (transforms, clipping,
 * texture subdivision, batching, ...) and forwards only normalized GPU work to
 * this interface. Adding a new graphics API therefore means implementing one
 * RenderBackend; game code and RenderInterface do not change.
 */
class RenderBackend
{
protected:
	SexyAppBase* mApp;

public:
	explicit RenderBackend(SexyAppBase* theApp) : mApp(theApp) {}
	virtual ~RenderBackend() = default;

	// Creates the device, queue and swapchain. The backend is fully usable once
	// this returns true. Implementations must tolerate being destroyed after a
	// partially failed Init().
	virtual bool Init() = 0;
	virtual void Shutdown() = 0;
	// Called when the native window surface was recreated (for example after
	// an Android activity returned from the background). Backends that keep
	// window-bound objects must rebuild them here; device resources survive.
	virtual bool RecreateSurface() { return true; }

	virtual const char* GetName() const = 0;
	virtual RenderBackendCapabilities GetCapabilities() const = 0;

	virtual RenderTextureHandle CreateTexture(int theWidth, int theHeight, PixelFormat theFormat, bool theRepeat) = 0;
	virtual void UploadTexture(RenderTextureHandle theTexture, int theWidth, int theHeight, const void* thePixels, PixelFormat theFormat) = 0;
	virtual void DestroyTexture(RenderTextureHandle theTexture) = 0;

	// Reads a tightly packed RGBA8 rectangle into theRGBA (row pitch = theWidth * 4).
	virtual bool ReadTexture(RenderTextureHandle theTexture, int theX, int theY, int theWidth, int theHeight, void* theRGBA) = 0;

	// Records a batch of vertices and indexed-range draw commands. Command
	// ranges refer to theVertices; commands may use different textures/states.
	virtual void Submit(const RenderVertex* theVertices, uint32_t theVertexCount,
		const RenderDrawCommand* theCommands, uint32_t theCommandCount) = 0;

	// Presents the accumulated frame and prepares for the next one.
	virtual void Present() = 0;

	// Sets the letterboxed, top-left-origin viewport in window pixel coordinates.
	virtual void SetViewport(int theX, int theY, int theWidth, int theHeight) = 0;
};

std::unique_ptr<RenderBackend> CreateRenderBackend(RenderBackendKind theKind, SexyAppBase* theApp);
bool IsRenderBackendAvailable(RenderBackendKind theKind);
const char* GetRenderBackendKindName(RenderBackendKind theKind);

}

#endif // PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERBACKEND_H
