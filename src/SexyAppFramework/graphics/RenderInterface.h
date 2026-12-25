/*
 * Portions of this file are based on the PopCap Games Framework
 * Copyright (C) 2005-2009 PopCap Games, Inc.
 *
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later AND LicenseRef-PopCap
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

#ifndef PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERINTERFACE_H
#define PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERINTERFACE_H

#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

#include "Common.h"
#include "graphics/Color.h"
#include "graphics/Image.h"
#include "graphics/NativeDisplay.h"
#include "graphics/RenderTypes.h"
#include "misc/Rect.h"
#include "misc/SexyMatrix.h"

namespace Sexy
{

class Image;
class MemoryImage;
class RenderBackend;
class RenderImage;
class SexyAppBase;
struct TextureData;

typedef std::set<RenderImage*> RenderImageSet;

/*
 * Backend-independent render front end.
 *
 * Game code talks to Graphics / RenderImage. Everything below the public
 * drawing methods up to the RenderBackend boundary is shared by all graphics
 * APIs: transforms, clipping, texture subdivision, batching and frame
 * presentation. No OpenGL or Vulkan type is visible here.
 */
class RenderInterface : public NativeDisplay
{
public:
	SexyAppBase*			mApp;

	mutable std::mutex		mCritSect;
	int						mWidth;
	int						mHeight;
	int						mDisplayWidth;
	int						mDisplayHeight;

	Rect					mPresentationRect;

	std::unique_ptr<RenderImage>	mScreenImage;

	int						mNextCursorX;
	int						mNextCursorY;
	int						mCursorX;
	int						mCursorY;

	RenderImageSet			mRenderImageSet;

	typedef std::list<SexyMatrix3> TransformStack;
	TransformStack mTransformStack;

	void					SetDrawMode(int theDrawMode);

public:
	void					AddRenderImage(RenderImage* theDDImage);
	void					RemoveRenderImage(RenderImage* theDDImage);
	void					Remove3DData(MemoryImage* theImage);
	void					SetImageSamplingMode(MemoryImage* theImage, ImageSamplingMode theMode);
	void					SetImageColorPreference(MemoryImage* theImage, ImageColorPreference thePreference);
	void					SetImageMemoryPreference(MemoryImage* theImage, ImageMemoryPreference thePreference);
	bool					HasImageTexture(const MemoryImage* theImage) const;

public:
	RenderInterface(SexyAppBase* theApp, RenderBackendKind theBackendKind = RenderBackendKind::Auto);
	~RenderInterface() override;

	RenderImage*			GetScreenImage();
	void					UpdateViewport();
	bool					Init();
	bool					RecreateSurface();
	bool					Redraw(Rect* theClipRect = nullptr);
	void					SetVideoOnlyDraw(bool videoOnly);

	void					SetCursorPos(int theCursorX, int theCursorY);

	RenderBackendKind		GetBackendKind() const { return mBackendKind; }
	const char*				GetBackendName() const;
	bool					SupportsMixedBlend() const { return mSupportsMixedBlend; }

public:
	void					PushTransform(const SexyMatrix3 &theTransform, bool concatenate = true);
	void					PopTransform();

	bool					PreDraw();
	void					Flush();

	bool					RecoverBits(MemoryImage* theImage);
	void					Blt(Image* theImage, float theX, float theY, const Rect& theSrcRect, const Color& theColor, int theDrawMode, bool linearFilter = true);
	void					BltClipF(Image* theImage, float theX, float theY, const Rect& theSrcRect, const Rect *theClipRect, const Color& theColor, int theDrawMode, bool linearFilter = true);
	void					BltMirror(Image* theImage, float theX, float theY, const Rect& theSrcRect, const Color& theColor, int theDrawMode, bool linearFilter = true);
	void					StretchBlt(Image* theImage,  const Rect& theDestRect, const Rect& theSrcRect, const Rect* theClipRect, const Color &theColor, int theDrawMode, bool fastStretch, bool mirror = false);
	void					BltRotated(Image* theImage, float theX, float theY, const Rect* theClipRect, const Color& theColor, int theDrawMode, double theRot, float theRotCenterX, float theRotCenterY, const Rect& theSrcRect);
	void					BltTransformed(Image* theImage, const Rect* theClipRect, const Color& theColor, int theDrawMode, const Rect &theSrcRect, const SexyMatrix3 &theTransform, bool linearFilter, float theX = 0, float theY = 0, bool center = false);
	void					DrawLine(double theStartX, double theStartY, double theEndX, double theEndY, const Color& theColor, int theDrawMode);
	void					FillRect(const Rect& theRect, const Color& theColor, int theDrawMode);
	void					DrawTriangle(const TriVertex &p1, const TriVertex &p2, const TriVertex &p3, const Color &theColor, int theDrawMode);
	void					DrawTriangleTex(const TriVertex &p1, const TriVertex &p2, const TriVertex &p3, const Color &theColor, int theDrawMode, Image *theTexture, bool blend = true);
	void					DrawTrianglesTex(const TriVertex theVertices[][3], int theNumTriangles, const Color &theColor, int theDrawMode, Image *theTexture, float tx = 0, float ty = 0, bool blend = true);
	void					DrawTrianglesTexMixed(const TriVertex theVertices[][3], int theNumTriangles, const Color &theColor, Image *theTexture, const uint8_t* theDrawModes, float tx = 0, float ty = 0, bool blend = true);
	void					DrawTrianglesTexStrip(const TriVertex theVertices[], int theNumTriangles, const Color &theColor, int theDrawMode, Image *theTexture, float tx = 0, float ty = 0, bool blend = true);

private:
	friend struct TextureData;

	std::unique_ptr<RenderBackend>	mBackend;
	RenderBackendKind		mBackendKind;
	std::unordered_map<MemoryImage*, std::unique_ptr<TextureData>>	mTextureData;
	std::unordered_map<const MemoryImage*, uint32_t>	mImageHints;
	uint32_t				mSupportedPixelFormats = 0;
	bool					mSupportsMixedBlend = false;
	int						mMaxTextureSize = 0;
	int						mMinTextureWidth = 8;
	int						mMinTextureHeight = 8;
	int						mMaxTextureWidth = 0;
	int						mMaxTextureHeight = 0;
	bool					mLinearFilter = false;

	std::vector<RenderVertex>	mVertices;
	uint32_t				mNumVertices = 0;
	uint32_t				mPrimitiveStart = 0;
	RenderPrimitiveType		mVertexMode = RenderPrimitiveType::Triangles;
	bool					mVertexModeActive = false;
	std::vector<RenderDrawCommand>	mDrawCommands;
	RenderDrawState			mDrawState;

	void					SetMixedBlendMode(bool theEnabled);
	void					SetLinearFilter(bool linear);
	TextureData*			CreateImageTexture(MemoryImage* theImage);
	uint32_t				GetImageFlags(const MemoryImage* theImage) const;
	void					GfxBindTexture(RenderTextureHandle theTexture, const float* theUvBounds, bool theClampUv);
	void					GfxBegin(RenderPrimitiveType theVertexMode);
	void					GfxAddVertices(const RenderVertex* arr, int arrCount);
	void					GfxAddVertices(VertexList& arr);
	void					GfxAddVertices(const TriVertex arr[][3], int arrCount, unsigned int theColor,
											float tx, float ty, float aMaxTotalU, float aMaxTotalV, const uint8_t* theDrawModes = nullptr);
	void					GfxEnd();
	void					GfxSubmit();
	void					GfxEnsureSpace(int theAdditional);
	void					GfxFlush();
	void					DiscardBufferedDraw();
	void					DrawPolyClipped(const Rect* clip, const VertexList& list);
	void					DoPolyTextureClip(VertexList& list);
};

}

#endif // PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERINTERFACE_H
