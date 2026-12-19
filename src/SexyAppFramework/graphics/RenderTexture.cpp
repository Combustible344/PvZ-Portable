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

#include "graphics/RenderTexture.h"
#include "graphics/RenderInterface.h"
#include "graphics/RenderBackend.h"
#include "graphics/Graphics.h"
#include "graphics/MemoryImage.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace Sexy;

namespace
{

// CPU-side texture format conversion. The render front end owns the color
// layout and padding rules; the backend only receives a packed upload.

void UploadImage8888(MemoryImage* img, int offx, int offy, int w, int h, int pitch, int dstH,
	bool padR, bool padB, RenderBackend& backend, RenderTextureHandle texture)
{
	std::vector<uint32_t> aDst(pitch * dstH);
	uint32_t* dst = aDst.data();

	if (img->mColorTable == nullptr)
	{
		uint32_t* srcRow = (uint32_t*)img->GetBits() + offy * img->GetWidth() + offx;
		uint32_t* dstRow = dst;
		for (int y = 0; y < h; y++)
		{
			uint32_t* s = srcRow;
			uint32_t* d = dstRow;
			for (int x = 0; x < w; x++)
				*d++ = ArgbToRgba(*s++);
			if (padR)
				*d = *(d - 1);
			srcRow += img->GetWidth();
			dstRow += pitch;
		}
	}
	else
	{
		uint8_t* srcRow = (uint8_t*)img->mColorIndices.get() + offy * img->GetWidth() + offx;
		uint32_t* dstRow = dst;
		uint32_t* pal = (uint32_t*)img->mColorTable.get();
		for (int y = 0; y < h; y++)
		{
			uint8_t* s = srcRow;
			uint32_t* d = dstRow;
			for (int x = 0; x < w; x++)
				*d++ = ArgbToRgba(pal[*s++]);
			if (padR)
				*d = *(d - 1);
			srcRow += img->GetWidth();
			dstRow += pitch;
		}
	}

	if (padB)
	{
		uint32_t* lastRow = dst + pitch * (h - 1);
		for (int y = h; y < dstH; y++)
			memcpy(dst + pitch * y, lastRow, pitch * sizeof(uint32_t));
	}

	backend.UploadTexture(texture, pitch, dstH, dst, PixelFormat_A8R8G8B8);
}

void UploadImage4444(MemoryImage* img, int offx, int offy, int w, int h, int pitch, int dstH,
	bool padR, bool padB, RenderBackend& backend, RenderTextureHandle texture)
{
	std::vector<uint16_t> aDst(pitch * dstH);
	uint16_t* dst = aDst.data();

	auto argbTo4444 = [](uint32_t p) -> uint16_t
	{
		return static_cast<uint16_t>(
			((p >> 8) & 0xF000) | ((p >> 4) & 0x0F00)
			| (p & 0x00F0) | ((p >> 28) & 0x000F));
	};

	if (img->mColorTable == nullptr)
	{
		uint32_t* srcRow = (uint32_t*)img->GetBits() + offy * img->GetWidth() + offx;
		uint16_t* dstRow = dst;
		for (int y = 0; y < h; y++)
		{
			uint32_t* s = srcRow;
			uint16_t* d = dstRow;
			for (int x = 0; x < w; x++)
				*d++ = argbTo4444(*s++);
			if (padR)
				*d = *(d - 1);
			srcRow += img->GetWidth();
			dstRow += pitch;
		}
	}
	else
	{
		uint8_t* srcRow = (uint8_t*)img->mColorIndices.get() + offy * img->GetWidth() + offx;
		uint16_t* dstRow = dst;
		uint32_t* pal = (uint32_t*)img->mColorTable.get();
		for (int y = 0; y < h; y++)
		{
			uint8_t* s = srcRow;
			uint16_t* d = dstRow;
			for (int x = 0; x < w; x++)
				*d++ = argbTo4444(pal[*s++]);
			if (padR)
				*d = *(d - 1);
			srcRow += img->GetWidth();
			dstRow += pitch;
		}
	}

	if (padB)
	{
		uint16_t* lastRow = dst + pitch * (h - 1);
		for (int y = h; y < dstH; y++)
			memcpy(dst + pitch * y, lastRow, pitch * sizeof(uint16_t));
	}

	backend.UploadTexture(texture, pitch, dstH, dst, PixelFormat_A4R4G4B4);
}

void UploadImage565(MemoryImage* img, int offx, int offy, int w, int h, int pitch, int dstH,
	bool padR, bool padB, RenderBackend& backend, RenderTextureHandle texture)
{
	std::vector<uint16_t> aDst(pitch * dstH);
	uint16_t* dst = aDst.data();

	auto argbTo565 = [](uint32_t p) -> uint16_t
	{
		return static_cast<uint16_t>(
			((p >> 8) & 0xF800) | ((p >> 5) & 0x07E0) | ((p >> 3) & 0x001F));
	};

	if (img->mColorTable == nullptr)
	{
		uint32_t* srcRow = (uint32_t*)img->GetBits() + offy * img->GetWidth() + offx;
		uint16_t* dstRow = dst;
		for (int y = 0; y < h; y++)
		{
			uint32_t* s = srcRow;
			uint16_t* d = dstRow;
			for (int x = 0; x < w; x++)
				*d++ = argbTo565(*s++);
			if (padR)
				*d = *(d - 1);
			srcRow += img->GetWidth();
			dstRow += pitch;
		}
	}
	else
	{
		uint8_t* srcRow = (uint8_t*)img->mColorIndices.get() + offy * img->GetWidth() + offx;
		uint16_t* dstRow = dst;
		uint32_t* pal = (uint32_t*)img->mColorTable.get();
		for (int y = 0; y < h; y++)
		{
			uint8_t* s = srcRow;
			uint16_t* d = dstRow;
			for (int x = 0; x < w; x++)
				*d++ = argbTo565(pal[*s++]);
			if (padR)
				*d = *(d - 1);
			srcRow += img->GetWidth();
			dstRow += pitch;
		}
	}

	if (padB)
	{
		uint16_t* lastRow = dst + pitch * (h - 1);
		for (int y = h; y < dstH; y++)
			memcpy(dst + pitch * y, lastRow, pitch * sizeof(uint16_t));
	}

	backend.UploadTexture(texture, pitch, dstH, dst, PixelFormat_R5G6B5);
}

void UploadImagePalette8(MemoryImage* img, int offx, int offy, int w, int h, int pitch, int dstH,
	bool padR, bool padB, RenderBackend& backend, RenderTextureHandle texture)
{
	std::vector<uint32_t> aDst(pitch * dstH);
	uint32_t* dst = aDst.data();
	uint8_t* srcRow = (uint8_t*)img->mColorIndices.get() + offy * img->GetWidth() + offx;
	uint32_t* dstRow = dst;
	uint32_t* pal = (uint32_t*)img->mColorTable.get();

	for (int y = 0; y < h; y++)
	{
		uint8_t* s = srcRow;
		uint32_t* d = dstRow;
		for (int x = 0; x < w; x++)
			*d++ = ArgbToRgba(pal[*s++]);
		if (padR)
			*d = *(d - 1);
		srcRow += img->GetWidth();
		dstRow += pitch;
	}

	if (padB)
	{
		uint32_t* lastRow = dst + pitch * (h - 1);
		for (int y = h; y < dstH; y++)
			memcpy(dst + pitch * y, lastRow, pitch * sizeof(uint32_t));
	}

	backend.UploadTexture(texture, pitch, dstH, dst, PixelFormat_Palette8);
}

void UploadImageTexture(MemoryImage* img, int offx, int offy, int texW, int texH, PixelFormat fmt,
	RenderBackend& backend, RenderTextureHandle texture)
{
	int w = std::min(texW, img->GetWidth() - offx);
	int h = std::min(texH, img->GetHeight() - offy);
	bool padR = w < texW;
	bool padB = h < texH;

	if (w <= 0 || h <= 0)
		return;

	switch (fmt)
	{
	case PixelFormat_A8R8G8B8: UploadImage8888(img, offx, offy, w, h, texW, texH, padR, padB, backend, texture); break;
	case PixelFormat_A4R4G4B4: UploadImage4444(img, offx, offy, w, h, texW, texH, padR, padB, backend, texture); break;
	case PixelFormat_R5G6B5: UploadImage565(img, offx, offy, w, h, texW, texH, padR, padB, backend, texture); break;
	case PixelFormat_Palette8: UploadImagePalette8(img, offx, offy, w, h, texW, texH, padR, padB, backend, texture); break;
	case PixelFormat_Unknown: break;
	}
}

int GetClosestPowerOf2Above(int n)
{
	int p = 1;
	while (p < n)
		p <<= 1;
	return p;
}

bool IsPowerOf2(int n)
{
	return n > 0 && (n & (n - 1)) == 0;
}

constexpr float kDefaultUvBounds[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

RenderVertex Interpolate(const RenderVertex& a, const RenderVertex& b, float t)
{
	RenderVertex r = a;
	r.sx = a.sx + t * (b.sx - a.sx);
	r.sy = a.sy + t * (b.sy - a.sy);
	r.tu = a.tu + t * (b.tu - a.tu);
	r.tv = a.tv + t * (b.tv - a.tv);
	if (a.color != b.color)
	{
		auto lerp = [&](int shift)
		{
			return (int)(((a.color >> shift) & 0xff) + t * (((b.color >> shift) & 0xff) - ((a.color >> shift) & 0xff)));
		};
		r.color = (lerp(0)) | (lerp(8) << 8) | (lerp(16) << 16) | (lerp(24) << 24);
	}
	return r;
}

float GetCoord(const RenderVertex& v, int n)
{
	switch (n)
	{
	case 0: return v.sx;
	case 1: return v.sy;
	case 2: return v.additive;
	case 3: return v.tu;
	case 4: return v.tv;
	default: return 0;
	}
}

}

void TextureData::GetBestTextureDimensions(int& w, int& h, bool isEdge, bool usePow2, uint32_t flags, const RenderInterface& owner)
{
	if (flags & RenderImageFlag_Use64By64Subdivisions)
	{
		w = h = 64;
		return;
	}

	static std::vector<int> sGoodSizes;
	const int aMaxTextureSize = owner.mMaxTextureSize;
	if ((int)sGoodSizes.size() != aMaxTextureSize)
	{
		sGoodSizes.resize(aMaxTextureSize);
		int pow2 = 1;
		for (int i = 0; i < aMaxTextureSize; i++)
		{
			if (i > pow2)
				pow2 <<= 1;
			int good = pow2;
			if (good - i > 64)
			{
				good >>= 1;
				while (true)
				{
					int leftover = i % good;
					if (leftover < 64 || IsPowerOf2(leftover))
						break;
					good >>= 1;
				}
			}
			sGoodSizes[i] = good;
		}
	}

	int aw = w, ah = h;
	if (usePow2)
	{
		if (isEdge || (flags & RenderImageFlag_MinimizeNumSubdivisions))
		{
			aw = aw >= owner.mMaxTextureWidth ? owner.mMaxTextureWidth : GetClosestPowerOf2Above(aw);
			ah = ah >= owner.mMaxTextureHeight ? owner.mMaxTextureHeight : GetClosestPowerOf2Above(ah);
		}
		else
		{
			aw = aw >= owner.mMaxTextureWidth ? owner.mMaxTextureWidth : sGoodSizes[aw];
			ah = ah >= owner.mMaxTextureHeight ? owner.mMaxTextureHeight : sGoodSizes[ah];
		}
	}
	aw = std::max(aw, owner.mMinTextureWidth);
	ah = std::max(ah, owner.mMinTextureHeight);
	w = aw;
	h = ah;
}

void TextureData::ReleaseTextures(RenderInterface& owner)
{
	owner.GfxFlush();
	if (owner.mBackend)
	{
		for (auto& piece : mTextures)
		{
			if (piece.mTexture != 0)
				owner.mBackend->DestroyTexture(piece.mTexture);
		}
	}
	mTextures.clear();
	mTexMemSize = 0;
}

void TextureData::CreateTextureDimensions(MemoryImage* theImage, const RenderInterface& owner)
{
	int aWidth = theImage->GetWidth();
	int aHeight = theImage->GetHeight();

	mTexPieceWidth = aWidth;
	mTexPieceHeight = aHeight;
	GetBestTextureDimensions(mTexPieceWidth, mTexPieceHeight, false, true, mImageFlags, owner);

	int aRightWidth = aWidth % mTexPieceWidth;
	int aRightHeight = mTexPieceHeight;
	if (aRightWidth > 0)
		GetBestTextureDimensions(aRightWidth, aRightHeight, true, true, mImageFlags, owner);
	else
		aRightWidth = mTexPieceWidth;

	int aBottomWidth = mTexPieceWidth;
	int aBottomHeight = aHeight % mTexPieceHeight;
	if (aBottomHeight > 0)
		GetBestTextureDimensions(aBottomWidth, aBottomHeight, true, true, mImageFlags, owner);
	else
		aBottomHeight = mTexPieceHeight;

	int aCornerWidth = aRightWidth;
	int aCornerHeight = aBottomHeight;
	GetBestTextureDimensions(aCornerWidth, aCornerHeight, true, true, mImageFlags, owner);

	mTexVecWidth = (aWidth + mTexPieceWidth - 1) / mTexPieceWidth;
	mTexVecHeight = (aHeight + mTexPieceHeight - 1) / mTexPieceHeight;
	mTextures.resize(mTexVecWidth * mTexVecHeight);

	for (auto& p : mTextures)
	{
		p.mTexture = 0;
		p.mWidth = mTexPieceWidth;
		p.mHeight = mTexPieceHeight;
	}
	for (unsigned i = mTexVecWidth - 1; i < mTextures.size(); i += mTexVecWidth)
	{
		mTextures[i].mWidth = aRightWidth;
		mTextures[i].mHeight = aRightHeight;
	}
	for (unsigned i = mTexVecWidth * (mTexVecHeight - 1); i < mTextures.size(); i++)
	{
		mTextures[i].mWidth = aBottomWidth;
		mTextures[i].mHeight = aBottomHeight;
	}
	mTextures.back().mWidth = aCornerWidth;
	mTextures.back().mHeight = aCornerHeight;

	mMaxTotalU = aWidth / (float)mTexPieceWidth;
	mMaxTotalV = aHeight / (float)mTexPieceHeight;
}

void TextureData::CreateTextures(MemoryImage* theImage, RenderInterface& owner)
{
	owner.GfxFlush();
	theImage->DeleteSWBuffers();

	PixelFormat aFormat = PixelFormat_A8R8G8B8;
	theImage->CommitBits();
	const uint32_t aRenderFlags = owner.GetImageFlags(theImage);

	if (!theImage->mHasAlpha && !theImage->mHasTrans
		&& (owner.mSupportedPixelFormats & PixelFormat_R5G6B5)
		&& !(aRenderFlags & RenderImageFlag_UseA8R8G8B8))
		aFormat = PixelFormat_R5G6B5;

	if ((aRenderFlags & RenderImageFlag_UseA4R4G4B4)
		&& aFormat == PixelFormat_A8R8G8B8
		&& (owner.mSupportedPixelFormats & PixelFormat_A4R4G4B4))
		aFormat = PixelFormat_A4R4G4B4;

	if (aFormat == PixelFormat_A8R8G8B8 && !(owner.mSupportedPixelFormats & PixelFormat_A8R8G8B8))
		aFormat = PixelFormat_A4R4G4B4;

	bool createTextures = false;
	if (mWidth != theImage->mWidth || mHeight != theImage->mHeight
		|| aFormat != mPixelFormat
		|| (aRenderFlags & RenderImageFlag_TextureMask) != mImageFlags)
	{
		ReleaseTextures(owner);
		mPixelFormat = aFormat;
		mImageFlags = aRenderFlags & RenderImageFlag_TextureMask;
		CreateTextureDimensions(theImage, owner);
		createTextures = true;
	}

	int aHeight = theImage->GetHeight();
	int aWidth = theImage->GetWidth();
	int fmtSize = (aFormat == PixelFormat_R5G6B5 || aFormat == PixelFormat_A4R4G4B4) ? 2 : 4;
	bool repeat = (mImageFlags & RenderImageFlag_Repeat) != 0;

	int idx = 0;
	for (int y = 0; y < aHeight; y += mTexPieceHeight)
	{
		for (int x = 0; x < aWidth; x += mTexPieceWidth, idx++)
		{
			Piece& piece = mTextures[idx];
			if (createTextures)
			{
				piece.mTexture = owner.mBackend->CreateTexture(piece.mWidth, piece.mHeight, aFormat, repeat);
				mTexMemSize += piece.mWidth * piece.mHeight * fmtSize;
			}
			UploadImageTexture(theImage, x, y, piece.mWidth, piece.mHeight, aFormat, *owner.mBackend, piece.mTexture);
		}
	}

	mWidth = theImage->mWidth;
	mHeight = theImage->mHeight;
	mBitsChangedCount = theImage->mBitsChangedCount;
	mPixelFormat = aFormat;
}

void TextureData::CheckCreateTextures(MemoryImage* theImage, RenderInterface& owner)
{
	const uint32_t aRenderFlags = owner.GetImageFlags(theImage);
	if (mPixelFormat == PixelFormat_Unknown
		|| theImage->mWidth != mWidth || theImage->mHeight != mHeight
		|| theImage->mBitsChangedCount != mBitsChangedCount
		|| (aRenderFlags & RenderImageFlag_TextureMask) != mImageFlags)
	{
		CreateTextures(theImage, owner);
		if (theImage->mPurgeBits)
			theImage->PurgeBits();
	}
	else if (theImage->mPurgeBits && theImage->mBits != nullptr)
		theImage->PurgeBits();
}

RenderTextureHandle TextureData::GetTexture(int x, int y, int& width, int& height,
	float& u1, float& v1, float& u2, float& v2, float* uvBounds)
{
	int tx = x / mTexPieceWidth, ty = y / mTexPieceHeight;
	Piece& p = mTextures[ty * mTexVecWidth + tx];

	int left = x % mTexPieceWidth, top = y % mTexPieceHeight;
	int right = std::min(left + width, p.mWidth);
	int bottom = std::min(top + height, p.mHeight);
	width = right - left;
	height = bottom - top;

	u1 = (float)left / p.mWidth;
	v1 = (float)top / p.mHeight;
	u2 = (float)right / p.mWidth;
	v2 = (float)bottom / p.mHeight;

	// Half-texel inset for shader UV clamping; midpoint fallback guarantees min <= max.
	float halfU = 0.5f / p.mWidth, halfV = 0.5f / p.mHeight;
	float midU = (u1 + u2) * 0.5f, midV = (v1 + v2) * 0.5f;
	uvBounds[0] = std::min(u1 + halfU, midU);
	uvBounds[1] = std::min(v1 + halfV, midV);
	uvBounds[2] = std::max(u2 - halfU, midU);
	uvBounds[3] = std::max(v2 - halfV, midV);
	return p.mTexture;
}

RenderTextureHandle TextureData::GetTextureF(float x, float y, float& width, float& height,
	float& u1, float& v1, float& u2, float& v2, float* uvBounds)
{
	int tx = (int)(x / mTexPieceWidth), ty = (int)(y / mTexPieceHeight);
	Piece& p = mTextures[ty * mTexVecWidth + tx];

	float left = x - tx * mTexPieceWidth;
	float top = y - ty * mTexPieceHeight;
	float right = std::min(left + width, (float)p.mWidth);
	float bottom = std::min(top + height, (float)p.mHeight);
	width = right - left;
	height = bottom - top;

	u1 = left / p.mWidth;
	v1 = top / p.mHeight;
	u2 = right / p.mWidth;
	v2 = bottom / p.mHeight;

	float halfU = 0.5f / p.mWidth, halfV = 0.5f / p.mHeight;
	float midU = (u1 + u2) * 0.5f, midV = (v1 + v2) * 0.5f;
	uvBounds[0] = std::min(u1 + halfU, midU);
	uvBounds[1] = std::min(v1 + halfV, midV);
	uvBounds[2] = std::max(u2 - halfU, midU);
	uvBounds[3] = std::max(v2 - halfV, midV);
	return p.mTexture;
}

void TextureData::Blt(RenderInterface& owner, float theX, float theY, const Rect& theSrcRect, const Color& theColor)
{
	int srcLeft = theSrcRect.mX;
	int srcTop = theSrcRect.mY;
	int srcRight = srcLeft + theSrcRect.mWidth;
	int srcBottom = srcTop + theSrcRect.mHeight;
	if (srcLeft >= srcRight || srcTop >= srcBottom)
		return;

	uint32_t aColor = theColor.ToGLColor();
	owner.mDrawState.useTexture = true;

	int srcX, srcY;
	float dstX, dstY;
	int w, h;
	float u1, v1, u2, v2;
	float uvb[4];

	srcY = srcTop;
	dstY = theY;
	while (srcY < srcBottom)
	{
		srcX = srcLeft;
		dstX = theX;
		while (srcX < srcRight)
		{
			w = srcRight - srcX;
			h = srcBottom - srcY;
			RenderTextureHandle tex = GetTexture(srcX, srcY, w, h, u1, v1, u2, v2, uvb);
			float x = dstX, y = dstY;

			RenderVertex v[4] = {
				{ x,     y,     0, aColor, u1, v1 },
				{ x,     y + h, 0, aColor, u1, v2 },
				{ x + w, y,     0, aColor, u2, v1 },
				{ x + w, y + h, 0, aColor, u2, v2 },
			};
			owner.GfxBindTexture(tex, uvb, true);
			owner.GfxBegin(RenderPrimitiveType::TriangleStrip);
			owner.GfxAddVertices(v, 4);
			owner.GfxEnd();

			srcX += w;
			dstX += w;
		}
		srcY += h;
		dstY += h;
	}
}

void TextureData::BltTransformed(RenderInterface& owner, const SexyMatrix3& theTrans, const Rect& theSrcRect,
	const Color& theColor, const Rect* theClipRect, float theX, float theY, bool center)
{
	int srcLeft = theSrcRect.mX;
	int srcTop = theSrcRect.mY;
	int srcRight = srcLeft + theSrcRect.mWidth;
	int srcBottom = srcTop + theSrcRect.mHeight;
	if (srcLeft >= srcRight || srcTop >= srcBottom)
		return;

	float startx = 0, starty = 0;
	if (center)
	{
		startx = -theSrcRect.mWidth / 2.0f;
		starty = -theSrcRect.mHeight / 2.0f;
	}

	uint32_t aColor = theColor.ToGLColor();
	owner.mDrawState.useTexture = true;

	int srcX, srcY;
	float dstX, dstY;
	int w, h;
	float u1, v1, u2, v2;
	float uvb[4];

	srcY = srcTop;
	dstY = starty;
	while (srcY < srcBottom)
	{
		srcX = srcLeft;
		dstX = startx;
		while (srcX < srcRight)
		{
			w = srcRight - srcX;
			h = srcBottom - srcY;
			RenderTextureHandle tex = GetTexture(srcX, srcY, w, h, u1, v1, u2, v2, uvb);

			float x = dstX, y = dstY;
			SexyVector2 p[4] = { {x, y}, {x, y + h}, {x + w, y}, {x + w, y + h} };
			SexyVector2 tp[4];
			for (int i = 0; i < 4; i++)
			{
				tp[i] = theTrans * p[i];
				tp[i].x += theX;
				tp[i].y += theY;
			}

			bool clipped = false;
			if (theClipRect)
			{
				int cl = theClipRect->mX, ct = theClipRect->mY;
				int cr = cl + theClipRect->mWidth, cb = ct + theClipRect->mHeight;
				for (int i = 0; i < 4; i++)
				{
					if (tp[i].x < cl || tp[i].x >= cr || tp[i].y < ct || tp[i].y >= cb)
					{
						clipped = true;
						break;
					}
				}
			}

			RenderVertex vtx[4] = {
				{ tp[0].x, tp[0].y, 0, aColor, u1, v1 },
				{ tp[1].x, tp[1].y, 0, aColor, u1, v2 },
				{ tp[2].x, tp[2].y, 0, aColor, u2, v1 },
				{ tp[3].x, tp[3].y, 0, aColor, u2, v2 },
			};
			owner.GfxBindTexture(tex, uvb, true);

			if (!clipped)
			{
				owner.GfxBegin(RenderPrimitiveType::TriangleStrip);
				owner.GfxAddVertices(vtx, 4);
				owner.GfxEnd();
			}
			else
			{
				VertexList vl;
				vl.push_back(vtx[0]);
				vl.push_back(vtx[1]);
				vl.push_back(vtx[3]);
				vl.push_back(vtx[2]);
				owner.DrawPolyClipped(theClipRect, vl);
			}

			srcX += w;
			dstX += w;
		}
		srcY += h;
		dstY += h;
	}
}

void TextureData::BltTriangles(RenderInterface& owner, const TriVertex theVertices[][3], int theNumTriangles,
	unsigned int theColor, float tx, float ty, bool clampUv, const uint8_t* theDrawModes)
{
	owner.mDrawState.useTexture = true;
	if (mMaxTotalU <= 1.0 && mMaxTotalV <= 1.0)
	{
		// Single-texture fast path
		Piece& piece = mTextures[0];
		float halfU = 0.5f / piece.mWidth;
		float halfV = 0.5f / piece.mHeight;
		float midU = mMaxTotalU * 0.5f;
		float midV = mMaxTotalV * 0.5f;
		float uvb[4] = {
			std::min(halfU, midU),
			std::min(halfV, midV),
			std::max(mMaxTotalU - halfU, midU),
			std::max(mMaxTotalV - halfV, midV)
		};
		owner.GfxBindTexture(piece.mTexture, uvb, clampUv);

		owner.GfxBegin(RenderPrimitiveType::Triangles);
		owner.GfxAddVertices(theVertices, theNumTriangles, theColor, tx, ty, mMaxTotalU, mMaxTotalV, theDrawModes);
		owner.GfxEnd();
		return;
	}

	// Multi-texture path
	for (int tri = 0; tri < theNumTriangles; tri++)
	{
		TriVertex* tv = (TriVertex*)theVertices[tri];
		RenderVertex vtx[3] = {
			{ tv[0].x + tx, tv[0].y + ty, 0, GetColorFromTriVertex(tv[0], theColor), tv[0].u * mMaxTotalU, tv[0].v * mMaxTotalV },
			{ tv[1].x + tx, tv[1].y + ty, 0, GetColorFromTriVertex(tv[1], theColor), tv[1].u * mMaxTotalU, tv[1].v * mMaxTotalV },
			{ tv[2].x + tx, tv[2].y + ty, 0, GetColorFromTriVertex(tv[2], theColor), tv[2].u * mMaxTotalU, tv[2].v * mMaxTotalV },
		};

		float minU = mMaxTotalU, minV = mMaxTotalV, maxU = 0, maxV = 0;
		for (int i = 0; i < 3; i++)
		{
			minU = std::min(minU, vtx[i].tu);
			maxU = std::max(maxU, vtx[i].tu);
			minV = std::min(minV, vtx[i].tv);
			maxV = std::max(maxV, vtx[i].tv);
		}

		VertexList master;
		master.push_back(vtx[0]);
		master.push_back(vtx[1]);
		master.push_back(vtx[2]);

		int aLeft = std::max(0, (int)floorf(minU));
		int aTop = std::max(0, (int)floorf(minV));
		int aRight = std::min(mTexVecWidth, (int)ceilf(maxU));
		int aBottom = std::min(mTexVecHeight, (int)ceilf(maxV));

		Piece& std0 = mTextures[0];
		for (int i = aTop; i < aBottom; i++)
		{
			for (int j = aLeft; j < aRight; j++)
			{
				Piece& piece = mTextures[i * mTexVecWidth + j];
				float halfU = 0.5f / piece.mWidth;
				float halfV = 0.5f / piece.mHeight;
				float uvb[4] = {
					std::min(halfU, 0.5f),
					std::min(halfV, 0.5f),
					std::max(1.0f - halfU, 0.5f),
					std::max(1.0f - halfV, 0.5f)
				};
				VertexList vl = master;
				for (int k = 0; k < 3; k++)
				{
					vl[k].tu -= j;
					vl[k].tv -= i;
					if (i == mTexVecHeight - 1)
						vl[k].tv *= (float)std0.mHeight / piece.mHeight;
					if (j == mTexVecWidth - 1)
						vl[k].tu *= (float)std0.mWidth / piece.mWidth;
				}
				owner.DoPolyTextureClip(vl);
				if (vl.size() >= 3)
				{
					if (theDrawModes != nullptr && theDrawModes[tri] == Graphics::DRAWMODE_ADDITIVE)
					{
						for (int k = 0; k < (int)vl.size(); k++)
						vl[k].additive = 1.0f;
					}
					owner.GfxBindTexture(piece.mTexture, uvb, clampUv);
					owner.GfxBegin(RenderPrimitiveType::TriangleFan);
					owner.GfxAddVertices(vl);
					owner.GfxEnd();
				}
			}
		}
	}
}
