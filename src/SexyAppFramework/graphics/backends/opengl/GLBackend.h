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

#ifndef PVZP_SEXYAPPFRAMEWORK_GRAPHICS_BACKENDS_OPENGL_GLBACKEND_H
#define PVZP_SEXYAPPFRAMEWORK_GRAPHICS_BACKENDS_OPENGL_GLBACKEND_H

#include "graphics/RenderBackend.h"

#include <memory>

namespace Sexy
{

// Called by the platform layer when it had to fall back to a desktop OpenGL
// 2.1 compatibility context instead of OpenGL ES 2.0.
void SetDesktopGLFallback(bool theFallback);

// OpenGL ES 2.0 / desktop OpenGL 2.1 compatibility backend. The OpenGL context
// and window are owned by the platform layer; this class owns all GPU objects
// created inside that context.
class GLBackend final : public RenderBackend
{
public:
	explicit GLBackend(SexyAppBase* theApp);
	~GLBackend() override;

	bool Init() override;
	void Shutdown() override;

	const char* GetName() const override;
	RenderBackendCapabilities GetCapabilities() const override;

	RenderTextureHandle CreateTexture(int theWidth, int theHeight, PixelFormat theFormat, bool theRepeat) override;
	void UploadTexture(RenderTextureHandle theTexture, int theWidth, int theHeight, const void* thePixels, PixelFormat theFormat) override;
	void DestroyTexture(RenderTextureHandle theTexture) override;
	bool ReadTexture(RenderTextureHandle theTexture, int theX, int theY, int theWidth, int theHeight, void* theRGBA) override;

	void Submit(const RenderVertex* theVertices, uint32_t theVertexCount,
		const RenderDrawCommand* theCommands, uint32_t theCommandCount) override;
	void Present() override;
	void SetViewport(int theX, int theY, int theWidth, int theHeight) override;

private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;

	void ApplyState(const RenderDrawState& theState);
};

}

#endif // PVZP_SEXYAPPFRAMEWORK_GRAPHICS_BACKENDS_OPENGL_GLBACKEND_H
