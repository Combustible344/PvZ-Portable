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

#ifndef PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERTEXTURE_H
#define PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERTEXTURE_H

#include "graphics/RenderBackend.h"
#include "graphics/Color.h"
#include "misc/Rect.h"
#include "misc/SexyMatrix.h"

namespace Sexy
{

class RenderInterface;
class MemoryImage;

// Internal texture-cache policy bits. These are deliberately private to the
// render framework: gameplay and resource code use the typed Image hint methods
// instead of manipulating texture formats or subdivision directly.
enum RenderImageFlags
{
	RenderImageFlag_MinimizeNumSubdivisions	=			0x0001,
	RenderImageFlag_Use64By64Subdivisions	=			0x0002,
	RenderImageFlag_UseA4R4G4B4				=			0x0004,
	RenderImageFlag_UseA8R8G8B8				=			0x0008,
	RenderImageFlag_Repeat					=			0x0010,
	RenderImageFlag_TextureMask				=			0x001F
};

// Internal per-image GPU texture cache, owned by RenderInterface's private
// resource table. The GPU resource behind mTexture belongs to the active
// RenderBackend.
struct TextureData
{
public:
	struct Piece
	{
		RenderTextureHandle mTexture = 0;
		int mWidth = 0;
		int mHeight = 0;
	};

	std::vector<Piece> mTextures;

	int mWidth = 0;
	int mHeight = 0;
	int mTexVecWidth = 0;
	int mTexVecHeight = 0;
	int mTexPieceWidth = 64;
	int mTexPieceHeight = 64;
	int mBitsChangedCount = 0;
	int mTexMemSize = 0;
	float mMaxTotalU = 0.0f;
	float mMaxTotalV = 0.0f;
	PixelFormat mPixelFormat = PixelFormat_Unknown;
	uint32_t mImageFlags = 0;

	TextureData() = default;
	~TextureData() = default;

	void ReleaseTextures(RenderInterface& owner);

	void CreateTextureDimensions(MemoryImage* theImage, const RenderInterface& owner);
	void CreateTextures(MemoryImage* theImage, RenderInterface& owner);
	void CheckCreateTextures(MemoryImage* theImage, RenderInterface& owner);
	RenderTextureHandle GetTexture(int x, int y, int& width, int& height, float& u1, float& v1, float& u2, float& v2, float* uvBounds);
	RenderTextureHandle GetTextureF(float x, float y, float& width, float& height, float& u1, float& v1, float& u2, float& v2, float* uvBounds);

	void Blt(RenderInterface& owner, float theX, float theY, const Rect& theSrcRect, const Color& theColor);
	void BltTransformed(RenderInterface& owner, const SexyMatrix3& theTrans, const Rect& theSrcRect, const Color& theColor,
		const Rect* theClipRect = nullptr, float theX = 0, float theY = 0, bool center = false);
	void BltTriangles(RenderInterface& owner, const TriVertex theVertices[][3], int theNumTriangles, unsigned int theColor,
		float tx = 0, float ty = 0, bool clampUv = true, const uint8_t* theDrawModes = nullptr);

private:
	static void GetBestTextureDimensions(int& w, int& h, bool isEdge, bool usePow2, uint32_t flags, const RenderInterface& owner);
};

}

#endif // PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERTEXTURE_H
