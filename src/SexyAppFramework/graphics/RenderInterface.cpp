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

#include "graphics/RenderInterface.h"
#include "graphics/RenderBackend.h"
#include "graphics/RenderImage.h"
#include "graphics/RenderTexture.h"
#include "graphics/Graphics.h"
#include "graphics/MemoryImage.h"
#include "SexyAppBase.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "misc/Log.h"
#include "platform/Platform.h"

using namespace Sexy;

namespace
{

constexpr int MAX_VERTICES = 16384;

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

template<class Pred>
struct PointClipper
{
	Pred mPred;

	void ClipPoint(int n, float clipVal, const RenderVertex& v1, const RenderVertex& v2, VertexList& out)
	{
		bool c1 = mPred(GetCoord(v1, n), clipVal);
		bool c2 = mPred(GetCoord(v2, n), clipVal);
		if (!c1)
		{
			if (!c2)
				out.push_back(v2);
			else
				out.push_back(Interpolate(v1, v2, (clipVal - GetCoord(v1, n)) / (GetCoord(v2, n) - GetCoord(v1, n))));
		}
		else if (!c2)
		{
			out.push_back(Interpolate(v1, v2, (clipVal - GetCoord(v1, n)) / (GetCoord(v2, n) - GetCoord(v1, n))));
			out.push_back(v2);
		}
	}

	void ClipPoints(int n, float clipVal, VertexList& in, VertexList& out)
	{
		if (in.size() < 2)
			return;
		ClipPoint(n, clipVal, in[in.size() - 1], in[0], out);
		for (int i = 0; i < in.size() - 1; i++)
			ClipPoint(n, clipVal, in[i], in[i + 1], out);
	}
};

}

RenderInterface::RenderInterface(SexyAppBase* theApp, RenderBackendKind theBackendKind)
	: mBackendKind(theBackendKind)
{
	mApp = theApp;
	mWidth = mApp->mWidth;
	mHeight = mApp->mHeight;
	mDisplayWidth = mWidth;
	mDisplayHeight = mHeight;
	mPresentationRect = Rect(0, 0, mWidth, mHeight);
	mNextCursorX = mNextCursorY = 0;
	mCursorX = mCursorY = 0;

	mBackend = CreateRenderBackend(theBackendKind, theApp);
	mVertices.resize(MAX_VERTICES);
}

RenderInterface::~RenderInterface()
{
	mScreenImage.reset();
	GfxFlush();

	if (mBackend)
	{
		for (auto& item : mTextureData)
		{
			if (item.second != nullptr)
				item.second->ReleaseTextures(*this);
		}
		mBackend->Shutdown();
		mBackend.reset();
	}
	mTextureData.clear();
	mImageHints.clear();
}

const char* RenderInterface::GetBackendName() const
{
	return mBackend ? mBackend->GetName() : "none";
}

void RenderInterface::SetDrawMode(int theDrawMode)
{
	mDrawState.blend = (theDrawMode == Graphics::DRAWMODE_NORMAL)
		? RenderBlendMode::Normal
		: RenderBlendMode::Additive;
}

void RenderInterface::SetMixedBlendMode(bool theEnabled)
{
	mDrawState.mixedBlend = theEnabled;
}

void RenderInterface::SetLinearFilter(bool linear)
{
	mLinearFilter = linear;
}

void RenderInterface::AddRenderImage(RenderImage* theRenderImage)
{
	std::scoped_lock lk(mCritSect);
	mRenderImageSet.insert(theRenderImage);
}

void RenderInterface::RemoveRenderImage(RenderImage* theRenderImage)
{
	std::scoped_lock lk(mCritSect);
	mRenderImageSet.erase(theRenderImage);
}

void RenderInterface::Remove3DData(MemoryImage* theImage)
{
	TextureData* aData = nullptr;
	{
		std::scoped_lock lk(mCritSect);
		auto aDataItr = mTextureData.find(theImage);
		if (aDataItr != mTextureData.end())
		{
			aData = aDataItr->second.release();
			mTextureData.erase(aDataItr);
		}
		mImageHints.erase(theImage);
	}
	if (aData != nullptr)
	{
		if (mBackend)
			aData->ReleaseTextures(*this);
		delete aData;
	}
}

void RenderInterface::SetImageSamplingMode(MemoryImage* theImage, ImageSamplingMode theMode)
{
	if (theImage == nullptr)
		return;
	std::scoped_lock lk(mCritSect);
	uint32_t& aFlags = mImageHints[theImage];
	if (theMode == ImageSamplingMode::Repeat)
		aFlags |= RenderImageFlag_Repeat;
	else
		aFlags &= ~RenderImageFlag_Repeat;
}

void RenderInterface::SetImageColorPreference(MemoryImage* theImage, ImageColorPreference thePreference)
{
	if (theImage == nullptr)
		return;
	std::scoped_lock lk(mCritSect);
	uint32_t& aFlags = mImageHints[theImage];
	aFlags &= ~(RenderImageFlag_UseA4R4G4B4 | RenderImageFlag_UseA8R8G8B8);
	if (thePreference == ImageColorPreference::LowColor)
		aFlags |= RenderImageFlag_UseA4R4G4B4;
	else if (thePreference == ImageColorPreference::HighColor)
		aFlags |= RenderImageFlag_UseA8R8G8B8;
}

void RenderInterface::SetImageMemoryPreference(MemoryImage* theImage, ImageMemoryPreference thePreference)
{
	if (theImage == nullptr)
		return;
	std::scoped_lock lk(mCritSect);
	uint32_t& aFlags = mImageHints[theImage];
	if (thePreference == ImageMemoryPreference::FavorFewerTextures)
		aFlags |= RenderImageFlag_MinimizeNumSubdivisions;
	else
		aFlags &= ~RenderImageFlag_MinimizeNumSubdivisions;
}

bool RenderInterface::HasImageTexture(const MemoryImage* theImage) const
{
	if (theImage == nullptr)
		return false;
	std::scoped_lock lk(mCritSect);
	return mTextureData.find(const_cast<MemoryImage*>(theImage)) != mTextureData.end();
}

uint32_t RenderInterface::GetImageFlags(const MemoryImage* theImage) const
{
	std::scoped_lock lk(mCritSect);
	auto anItr = mImageHints.find(theImage);
	return anItr != mImageHints.end() ? anItr->second : 0;
}

RenderImage* RenderInterface::GetScreenImage()
{
	return mScreenImage.get();
}

void RenderInterface::UpdateViewport()
{
	GfxFlush();
	int vx = 0, vy = 0, vw, vh;

#ifdef __SWITCH__
	int width = 1280, height = 720;
#else
	int width, height;
	if (GetPlatform() == nullptr)
		return;
	GetPlatform()->GetDrawableSize(width, height);
#endif
	if (width <= 0 || height <= 0)
		return;

	int windowWidth = width, windowHeight = height;
#ifndef __SWITCH__
	GetPlatform()->GetWindowSize(windowWidth, windowHeight);
#endif
	if (windowWidth <= 0 || windowHeight <= 0)
		return;

	vw = width;
	vh = height;

	// Letterbox to 4:3
	if (width * 3 > height * 4)
	{
		vw = height * 4 / 3;
		vx = (width - vw) / 2;
	}
	else if (width * 3 < height * 4)
	{
		vh = width * 3 / 4;
		vy = (height - vh) / 2;
	}

	if (mBackend)
		mBackend->SetViewport(vx, vy, vw, vh);

	mPresentationRect = Rect(
		windowWidth * vx / width,
		windowHeight * vy / height,
		windowWidth * vw / width,
		windowHeight * vh / height);
}

bool RenderInterface::Init()
{
	GfxFlush();

	if (!mBackend)
	{
		LogErrorLn("Render backend unavailable: {}", GetRenderBackendKindName(mBackendKind));
		return false;
	}

	if (!mBackend->Init())
	{
		LogErrorLn("Failed to initialize render backend: {}", mBackend->GetName());
		return false;
	}
	const RenderBackendCapabilities caps = mBackend->GetCapabilities();
	mMaxTextureSize = caps.maxTextureSize;
	mSupportedPixelFormats = caps.supportedPixelFormats;
	mSupportsMixedBlend = caps.supportsMixedBlend;
	mMinTextureWidth = 8;
	mMinTextureHeight = 8;
	mMaxTextureWidth = mMaxTextureSize;
	mMaxTextureHeight = mMaxTextureSize;
	mLinearFilter = false;

	mVertices.resize(MAX_VERTICES);
	mNumVertices = 0;
	mPrimitiveStart = 0;
	mVertexModeActive = false;
	mDrawCommands.clear();
	mDrawState = {};

	mRGBBits = 32;
	mRedBits = 8;
	mGreenBits = 8;
	mBlueBits = 8;
	mRedShift = 0;
	mGreenShift = 8;
	mBlueShift = 16;
	mRedMask = 0xFFu << mRedShift;
	mGreenMask = 0xFFu << mGreenShift;
	mBlueMask = 0xFFu << mBlueShift;

	SetVideoOnlyDraw(false);

	LogInfoLn("Render backend initialized: {} (max texture {}px, pixel formats 0x{:x})",
		mBackend->GetName(), mMaxTextureSize, mSupportedPixelFormats);
	return true;
}

bool RenderInterface::RecreateSurface()
{
	if (mBackend == nullptr)
		return false;
	// Draw commands recorded before the surface was lost belong to the old
	// target. Do not submit them here: on Vulkan, GfxFlush would begin a frame
	// on the old swapchain that is still active when the backend destroys the
	// render pass/swapchain, so the next PresentFrame ends a dead render pass.
	// The caller marks every widget dirty after this call and regenerates the
	// complete frame on the new surface.
	DiscardBufferedDraw();
	if (!mBackend->RecreateSurface())
	{
		LogErrorLn("Failed to recreate render surface for {}", mBackend->GetName());
		return false;
	}
	UpdateViewport();
	return true;
}

bool RenderInterface::Redraw(Rect*)
{
	Flush();
	return true;
}

void RenderInterface::SetVideoOnlyDraw(bool)
{
	mScreenImage = std::make_unique<RenderImage>(this);
	mScreenImage->mWidth = mWidth;
	mScreenImage->mHeight = mHeight;
	mScreenImage->SetImageMode(false, false);
}

void RenderInterface::SetCursorPos(int x, int y)
{
	mNextCursorX = x;
	mNextCursorY = y;
}

void RenderInterface::PushTransform(const SexyMatrix3& theTransform, bool concatenate)
{
	if (mTransformStack.empty() || !concatenate)
		mTransformStack.push_back(theTransform);
	else
		mTransformStack.push_back(theTransform * mTransformStack.back());
}

void RenderInterface::PopTransform()
{
	if (!mTransformStack.empty())
		mTransformStack.pop_back();
}

bool RenderInterface::PreDraw()
{
	SetMixedBlendMode(false);
	SetDrawMode(Graphics::DRAWMODE_NORMAL);
	return true;
}

void RenderInterface::Flush()
{
	GfxFlush();
	if (mBackend)
		mBackend->Present();
}

void RenderInterface::GfxBindTexture(RenderTextureHandle theTexture, const float* theUvBounds, bool theClampUv)
{
	mDrawState.texture = theTexture;
	mDrawState.linearFilter = mLinearFilter;
	mDrawState.clampUv = theClampUv;
	memcpy(mDrawState.uvBounds, theUvBounds, sizeof(mDrawState.uvBounds));
}

void RenderInterface::GfxBegin(RenderPrimitiveType theMode)
{
	if (mVertexModeActive)
		return;
	mVertexModeActive = true;
	mVertexMode = theMode;
	mPrimitiveStart = mNumVertices;
}

void RenderInterface::GfxEnsureSpace(int theAdditional)
{
	if (!mVertexModeActive || mNumVertices + theAdditional <= MAX_VERTICES)
		return;
	RenderPrimitiveType oldMode = mVertexMode;
	GfxEnd();
	GfxSubmit();
	GfxBegin(oldMode);
}

void RenderInterface::GfxAddVertices(const RenderVertex* arr, int arrCount)
{
	if (!mVertexModeActive)
		return;
	if (arrCount <= 0)
		return;

	GfxEnsureSpace(arrCount);
	if (mVertices.size() < (size_t)mNumVertices + (size_t)arrCount)
		mVertices.resize((size_t)mNumVertices + (size_t)arrCount);
	memcpy(mVertices.data() + mNumVertices, arr, sizeof(RenderVertex) * arrCount);
	mNumVertices += arrCount;
}

void RenderInterface::GfxAddVertices(VertexList& arr)
{
	GfxAddVertices(arr.mVerts, (int)arr.size());
}

void RenderInterface::GfxAddVertices(const TriVertex arr[][3], int arrCount, unsigned int theColor,
	float tx, float ty, float aMaxTotalU, float aMaxTotalV, const uint8_t* theDrawModes)
{
	if (!mVertexModeActive)
		return;
	if (arrCount <= 0)
		return;

	GfxEnsureSpace(arrCount * 3);
	if (mVertices.size() < (size_t)mNumVertices + (size_t)arrCount * 3)
		mVertices.resize((size_t)mNumVertices + (size_t)arrCount * 3);

	RenderVertex* dst = mVertices.data() + mNumVertices;
	for (int tri = 0; tri < arrCount; tri++)
	{
		const TriVertex* v = arr[tri];
		for (int i = 0; i < 3; i++)
		{
			dst[i].sx = v[i].x + tx;
			dst[i].sy = v[i].y + ty;
			dst[i].additive = theDrawModes != nullptr && theDrawModes[tri] == Graphics::DRAWMODE_ADDITIVE ? 1.0f : 0.0f;
			dst[i].color = GetColorFromTriVertex(v[i], theColor);
			dst[i].tu = v[i].u * aMaxTotalU;
			dst[i].tv = v[i].v * aMaxTotalV;
		}
		dst += 3;
		mNumVertices += 3;
	}
}

void RenderInterface::GfxEnd()
{
	if (!mVertexModeActive)
		return;

	const RenderPrimitiveType aMode = mVertexMode;
	const uint32_t aFirst = mPrimitiveStart;
	const uint32_t aCount = mNumVertices - aFirst;
	mVertexModeActive = false;

	if (aMode == RenderPrimitiveType::TriangleFan)
	{
		// Vulkan has no triangle-fan topology. Expand fans once in the shared
		// layer so every backend sees the same primitive stream.
		if (aCount < 3)
		{
			mNumVertices = aFirst;
			return;
		}
		std::vector<RenderVertex> fan(mVertices.begin() + aFirst, mVertices.begin() + aFirst + aCount);
		const uint32_t aExpanded = (aCount - 2) * 3;
		if (mVertices.size() < (size_t)aFirst + aExpanded)
			mVertices.resize((size_t)aFirst + aExpanded);
		uint32_t out = aFirst;
		for (uint32_t i = 1; i + 1 < aCount; i++)
		{
			mVertices[out++] = fan[0];
			mVertices[out++] = fan[i];
			mVertices[out++] = fan[i + 1];
		}
		mNumVertices = out;
		mDrawCommands.push_back({ RenderPrimitiveType::Triangles, aFirst, aExpanded, mDrawState });
		return;
	}

	if (aCount > 0)
		mDrawCommands.push_back({ aMode, aFirst, aCount, mDrawState });
}

void RenderInterface::GfxSubmit()
{
	if (mDrawCommands.empty())
		return;
	if (mBackend)
		mBackend->Submit(mVertices.data(), mNumVertices, mDrawCommands.data(), (uint32_t)mDrawCommands.size());
	mDrawCommands.clear();
	mNumVertices = 0;
}

void RenderInterface::GfxFlush()
{
	GfxEnd();
	GfxSubmit();
}

void RenderInterface::DiscardBufferedDraw()
{
	mVertexModeActive = false;
	mPrimitiveStart = 0;
	mNumVertices = 0;
	mDrawCommands.clear();
}

TextureData* RenderInterface::CreateImageTexture(MemoryImage* theImage)
{
	TextureData* aData = nullptr;
	{
		std::scoped_lock lk(mCritSect);
		auto& aSlot = mTextureData[theImage];
		if (aSlot == nullptr)
			aSlot = std::make_unique<TextureData>();
		aData = aSlot.get();
	}

	aData->CheckCreateTextures(theImage, *this);
	return aData->mPixelFormat != PixelFormat_Unknown ? aData : nullptr;
}

bool RenderInterface::RecoverBits(MemoryImage* theImage)
{
	GfxFlush();
	if (!mBackend)
		return false;
	TextureData* data = nullptr;
	{
		std::scoped_lock lk(mCritSect);
		auto aDataItr = mTextureData.find(theImage);
		if (aDataItr == mTextureData.end() || aDataItr->second == nullptr)
			return false;
		data = aDataItr->second.get();
	}
	if (data->mBitsChangedCount != theImage->mBitsChangedCount)
		return false;
	if (data->mPixelFormat != PixelFormat_A8R8G8B8 && !theImage->mFilePath.empty())
		return false;

	for (int row = 0; row < data->mTexVecHeight; row++)
	{
		for (int col = 0; col < data->mTexVecWidth; col++)
		{
			TextureData::Piece& piece = data->mTextures[row * data->mTexVecWidth + col];
			int offx = col * data->mTexPieceWidth;
			int offy = row * data->mTexPieceHeight;
			int w = std::min(theImage->mWidth - offx, piece.mWidth);
			int h = std::min(theImage->mHeight - offy, piece.mHeight);

			std::vector<uint32_t> buf((size_t)w * (size_t)h);
			if (!mBackend->ReadTexture(piece.mTexture, 0, 0, w, h, buf.data()))
				return false;

			uint32_t* dst = theImage->GetBits() + offy * theImage->GetWidth() + offx;
			const uint32_t* src = buf.data();
			for (int r = 0; r < h; r++)
			{
				for (int c = 0; c < w; c++)
					dst[c] = RgbaToArgb(src[c]);
				src += w;
				dst += theImage->GetWidth();
			}
		}
	}
	return true;
}

void RenderInterface::Blt(Image* theImage, float theX, float theY,
	const Rect& theSrcRect, const Color& theColor, int theDrawMode, bool linearFilter)
{
	if (!mTransformStack.empty())
	{
		BltClipF(theImage, theX, theY, theSrcRect, nullptr, theColor, theDrawMode, linearFilter);
		return;
	}
	if (!PreDraw())
		return;

	MemoryImage* mem = (MemoryImage*)theImage;
	TextureData* data = CreateImageTexture(mem);
	if (data == nullptr)
		return;

	SetDrawMode(theDrawMode);
	SetLinearFilter(linearFilter);
	data->Blt(*this, theX, theY, theSrcRect, theColor);
}

void RenderInterface::BltClipF(Image* theImage, float theX, float theY,
	const Rect& theSrcRect, const Rect* theClipRect, const Color& theColor, int theDrawMode, bool linearFilter)
{
	SexyTransform2D t;
	t.Translate(theX, theY);
	BltTransformed(theImage, theClipRect, theColor, theDrawMode, theSrcRect, t, linearFilter);
}

void RenderInterface::BltMirror(Image* theImage, float theX, float theY,
	const Rect& theSrcRect, const Color& theColor, int theDrawMode, bool linearFilter)
{
	SexyTransform2D t;
	t.Translate(-theSrcRect.mWidth, 0);
	t.Scale(-1, 1);
	t.Translate(theX, theY);
	BltTransformed(theImage, nullptr, theColor, theDrawMode, theSrcRect, t, linearFilter);
}

void RenderInterface::StretchBlt(Image* theImage, const Rect& theDestRect,
	const Rect& theSrcRect, const Rect* theClipRect, const Color& theColor,
	int theDrawMode, bool fastStretch, bool mirror)
{
	float xs = (float)theDestRect.mWidth / theSrcRect.mWidth;
	float ys = (float)theDestRect.mHeight / theSrcRect.mHeight;

	SexyTransform2D t;
	if (mirror)
	{
		t.Translate(-theSrcRect.mWidth, 0);
		t.Scale(-xs, ys);
	}
	else
		t.Scale(xs, ys);

	t.Translate(theDestRect.mX, theDestRect.mY);
	BltTransformed(theImage, theClipRect, theColor, theDrawMode, theSrcRect, t, !fastStretch);
}

void RenderInterface::BltRotated(Image* theImage, float theX, float theY,
	const Rect* theClipRect, const Color& theColor, int theDrawMode,
	double theRot, float theRotCenterX, float theRotCenterY, const Rect& theSrcRect)
{
	SexyTransform2D t;
	t.Translate(-theRotCenterX, -theRotCenterY);
	t.RotateRad(theRot);
	t.Translate(theX + theRotCenterX, theY + theRotCenterY);
	BltTransformed(theImage, theClipRect, theColor, theDrawMode, theSrcRect, t, true);
}

void RenderInterface::BltTransformed(Image* theImage, const Rect* theClipRect,
	const Color& theColor, int theDrawMode, const Rect& theSrcRect,
	const SexyMatrix3& theTransform, bool linearFilter, float theX, float theY, bool center)
{
	if (!PreDraw())
		return;

	MemoryImage* mem = (MemoryImage*)theImage;
	TextureData* data = CreateImageTexture(mem);
	if (data == nullptr)
		return;

	SetDrawMode(theDrawMode);
	SetLinearFilter(linearFilter);

	if (!mTransformStack.empty())
	{
		if (theX != 0 || theY != 0)
		{
			SexyTransform2D t;
			if (center)
				t.Translate(-theSrcRect.mWidth / 2.0f, -theSrcRect.mHeight / 2.0f);
			t = theTransform * t;
			t.Translate(theX, theY);
			t = mTransformStack.back() * t;
			data->BltTransformed(*this, t, theSrcRect, theColor, theClipRect);
		}
		else
		{
			SexyTransform2D t = mTransformStack.back() * theTransform;
			data->BltTransformed(*this, t, theSrcRect, theColor, theClipRect, theX, theY, center);
		}
	}
	else
	{
		data->BltTransformed(*this, theTransform, theSrcRect, theColor, theClipRect, theX, theY, center);
	}
}

void RenderInterface::DrawLine(double x1, double y1, double x2, double y2,
	const Color& theColor, int theDrawMode)
{
	if (!PreDraw())
		return;
	SetDrawMode(theDrawMode);

	float fx1 = x1, fy1 = y1, fx2 = x2, fy2 = y2;
	if (!mTransformStack.empty())
	{
		SexyVector2 p1(x1, y1), p2(x2, y2);
		p1 = mTransformStack.back() * p1;
		p2 = mTransformStack.back() * p2;
		fx1 = p1.x;
		fy1 = p1.y;
		fx2 = p2.x;
		fy2 = p2.y;
	}

	mDrawState.useTexture = false;
	uint32_t c = theColor.ToGLColor();
	RenderVertex v[3] = {
		{ fx1, fy1, 0, c, 0, 0 },
		{ fx2, fy2, 0, c, 0, 0 },
		{ fx2 + 0.5f, fy2 + 0.5f, 0, c, 0, 0 },
	};
	GfxBegin(RenderPrimitiveType::LineStrip);
	GfxAddVertices(v, 3);
	GfxEnd();
}

void RenderInterface::FillRect(const Rect& theRect, const Color& theColor, int theDrawMode)
{
	if (!PreDraw())
		return;
	SetDrawMode(theDrawMode);

	float x = theRect.mX, y = theRect.mY;
	float w = theRect.mWidth, h = theRect.mHeight;
	uint32_t c = theColor.ToGLColor();

	RenderVertex v[4] = {
		{ x,     y,     0, c, 0, 0 },
		{ x,     y + h, 0, c, 0, 0 },
		{ x + w, y,     0, c, 0, 0 },
		{ x + w, y + h, 0, c, 0, 0 },
	};

	if (!mTransformStack.empty())
	{
		SexyVector2 p[4] = { {x, y}, {x, y + h}, {x + w, y}, {x + w, y + h} };
		for (int i = 0; i < 4; i++)
		{
			p[i] = mTransformStack.back() * p[i];
			v[i].sx = p[i].x;
			v[i].sy = p[i].y;
		}
	}

	mDrawState.useTexture = false;
	GfxBegin(RenderPrimitiveType::TriangleStrip);
	GfxAddVertices(v, 4);
	GfxEnd();
}

void RenderInterface::DrawTriangle(const TriVertex& p1, const TriVertex& p2, const TriVertex& p3,
	const Color& theColor, int theDrawMode)
{
	if (!PreDraw())
		return;
	SetDrawMode(theDrawMode);

	uint32_t c = theColor.ToGLColor();
	mDrawState.useTexture = false;

	RenderVertex v[3] = {
		{ p1.x, p1.y, 0, GetColorFromTriVertex(p1, c), 0, 0 },
		{ p2.x, p2.y, 0, GetColorFromTriVertex(p2, c), 0, 0 },
		{ p3.x, p3.y, 0, GetColorFromTriVertex(p3, c), 0, 0 },
	};
	GfxBegin(RenderPrimitiveType::Triangles);
	GfxAddVertices(v, 3);
	GfxEnd();
}

void RenderInterface::DrawTriangleTex(const TriVertex& p1, const TriVertex& p2, const TriVertex& p3,
	const Color& theColor, int theDrawMode, Image* theTexture, bool blend)
{
	TriVertex arr[1][3] = { {p1, p2, p3} };
	DrawTrianglesTex(arr, 1, theColor, theDrawMode, theTexture, blend);
}

void RenderInterface::DrawTrianglesTex(const TriVertex theVertices[][3], int theNumTriangles,
	const Color& theColor, int theDrawMode, Image* theTexture, float tx, float ty, bool blend)
{
	if (!PreDraw())
		return;

	MemoryImage* mem = (MemoryImage*)theTexture;
	TextureData* data = CreateImageTexture(mem);
	if (data == nullptr)
		return;

	SetDrawMode(theDrawMode);
	SetLinearFilter(blend);

	uint32_t c = theColor.ToGLColor();
	bool clampUv = (GetImageFlags(mem) & RenderImageFlag_Repeat) == 0;
	data->BltTriangles(*this, theVertices, theNumTriangles, c, tx, ty, clampUv);
}

void RenderInterface::DrawTrianglesTexMixed(const TriVertex theVertices[][3], int theNumTriangles,
	const Color& theColor, Image* theTexture, const uint8_t* theDrawModes, float tx, float ty, bool blend)
{
	if (!PreDraw())
		return;

	MemoryImage* mem = (MemoryImage*)theTexture;
	TextureData* data = CreateImageTexture(mem);
	if (data == nullptr)
		return;

	SetMixedBlendMode(true);
	SetLinearFilter(blend);

	uint32_t c = theColor.ToGLColor();
	bool clampUv = (GetImageFlags(mem) & RenderImageFlag_Repeat) == 0;
	data->BltTriangles(*this, theVertices, theNumTriangles, c, tx, ty, clampUv, theDrawModes);

	SetMixedBlendMode(false);
	SetDrawMode(Graphics::DRAWMODE_NORMAL);
}

void RenderInterface::DrawTrianglesTexStrip(const TriVertex theVertices[], int theNumTriangles,
	const Color& theColor, int theDrawMode, Image* theTexture, float tx, float ty, bool blend)
{
	TriVertex batch[100][3];
	int done = 0;
	while (done < theNumTriangles)
	{
		int n = std::min(100, theNumTriangles - done);
		for (int i = 0; i < n; i++)
		{
			batch[i][0] = theVertices[done];
			batch[i][1] = theVertices[done + 1];
			batch[i][2] = theVertices[done + 2];
			done++;
		}
		DrawTrianglesTex(batch, n, theColor, theDrawMode, theTexture, tx, ty, blend);
	}
}

void RenderInterface::DrawPolyClipped(const Rect* clip, const VertexList& list)
{
	VertexList l1, l2;
	l1 = list;

	int left = clip->mX, top = clip->mY;
	int right = left + clip->mWidth, bottom = top + clip->mHeight;

	VertexList* in = &l1;
	VertexList* out = &l2;
	PointClipper<std::less<float>> lc;
	PointClipper<std::greater_equal<float>> gc;

	lc.ClipPoints(0, left, *in, *out);
	std::swap(in, out);
	out->clear();
	lc.ClipPoints(1, top, *in, *out);
	std::swap(in, out);
	out->clear();
	gc.ClipPoints(0, right, *in, *out);
	std::swap(in, out);
	out->clear();
	gc.ClipPoints(1, bottom, *in, *out);

	if (out->size() >= 3)
	{
		GfxBegin(RenderPrimitiveType::TriangleFan);
		GfxAddVertices(*out);
		GfxEnd();
	}
}

void RenderInterface::DoPolyTextureClip(VertexList& list)
{
	VertexList l2;
	VertexList* in = &list;
	VertexList* out = &l2;
	PointClipper<std::less<float>> lc;
	PointClipper<std::greater_equal<float>> gc;

	lc.ClipPoints(3, 0, *in, *out);
	std::swap(in, out);
	out->clear();
	lc.ClipPoints(4, 0, *in, *out);
	std::swap(in, out);
	out->clear();
	gc.ClipPoints(3, 1, *in, *out);
	std::swap(in, out);
	out->clear();
	gc.ClipPoints(4, 1, *in, *out);
}
