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

#include "RenderImage.h"
#include "misc/Debug.h"
#include "graphics/RenderInterface.h"
#include "SexyAppBase.h"
#include "Image.h"

using namespace Sexy;

RenderImage::RenderImage() : MemoryImage(gSexyAppBase)
{
	mRenderInterface = gSexyAppBase->mRenderInterface.get();
	if (mRenderInterface)
		mRenderInterface->AddRenderImage(this);
}

RenderImage::RenderImage(RenderInterface *theRenderInterface)
	: MemoryImage(theRenderInterface ? theRenderInterface->mApp : gSexyAppBase)
{
	mRenderInterface = theRenderInterface;
	if (mRenderInterface)
		mRenderInterface->AddRenderImage(this);
}

RenderImage::~RenderImage()
{
	if (mRenderInterface)
		mRenderInterface->RemoveRenderImage(this);
}

void RenderImage::Create(int theWidth, int theHeight)
{
	MemoryImage::Create(theWidth, theHeight);
}

bool RenderImage::IsHardwareAccelerated() const
{
	return mRenderInterface != nullptr;
}

bool RenderImage::SupportsMixedBlend() const
{
	return mRenderInterface != nullptr
		&& mRenderInterface->GetScreenImage() == this
		&& mRenderInterface->SupportsMixedBlend();
}

void RenderImage::PurgeBits()
{
	mPurgeBits = true;

#ifdef PVZP_LOW_MEMORY
	if (mBits == nullptr)
	{
		MemoryImage::PurgeBits();
		return;
	}
#endif
	CommitBits();
	GetBits();

	MemoryImage::PurgeBits();
}

void RenderImage::FillRect(const Rect& theRect, const Color& theColor, int theDrawMode)
{
	mRenderInterface->FillRect(theRect,theColor,theDrawMode);
}

void RenderImage::DrawLine(double theStartX, double theStartY, double theEndX, double theEndY, const Color& theColor, int theDrawMode)
{
	mRenderInterface->DrawLine(theStartX,theStartY,theEndX,theEndY,theColor,theDrawMode);
}

void RenderImage::Blt(Image* theImage, int theX, int theY, const Rect& theSrcRect, const Color& theColor, int theDrawMode, bool linearFilter)
{
	theImage->mDrawn = true;

	//if (gDebug)
	//	mApp->CopyToClipboard("+DDImage::Blt");

	DBG_ASSERTE((theColor.mRed >= 0) && (theColor.mRed <= 255));
	DBG_ASSERTE((theColor.mGreen >= 0) && (theColor.mGreen <= 255));
	DBG_ASSERTE((theColor.mBlue >= 0) && (theColor.mBlue <= 255));
	DBG_ASSERTE((theColor.mAlpha >= 0) && (theColor.mAlpha <= 255));

	CommitBits();

	mRenderInterface->Blt(theImage,theX,theY,theSrcRect,theColor,theDrawMode,linearFilter);
}

void RenderImage::BltF(Image* theImage, float theX, float theY, const Rect& theSrcRect, const Rect &theClipRect, const Color& theColor, int theDrawMode)
{
	theImage->mDrawn = true;

	FRect aClipRect(theClipRect.mX,theClipRect.mY,theClipRect.mWidth,theClipRect.mHeight);
	FRect aDestRect(theX,theY,theSrcRect.mWidth,theSrcRect.mHeight);

	FRect anIntersect = aDestRect.Intersection(aClipRect);
	if (anIntersect.mWidth!=aDestRect.mWidth || anIntersect.mHeight!=aDestRect.mHeight)
	{
		if (anIntersect.mWidth!=0 && anIntersect.mHeight!=0)
			mRenderInterface->BltClipF(theImage,theX,theY,theSrcRect,&theClipRect,theColor,theDrawMode);
	}
	else
		mRenderInterface->Blt(theImage,theX,theY,theSrcRect,theColor,theDrawMode,true);
}

void RenderImage::BltRotated(Image* theImage, float theX, float theY, const Rect &theSrcRect, const Rect& theClipRect, const Color& theColor, int theDrawMode, double theRot, float theRotCenterX, float theRotCenterY)
{
	theImage->mDrawn = true;

	CommitBits();

	mRenderInterface->BltRotated(theImage,theX,theY,&theClipRect,theColor,theDrawMode,theRot,theRotCenterX,theRotCenterY,theSrcRect);
}

void RenderImage::StretchBlt(Image* theImage, const Rect& theDestRect, const Rect& theSrcRect, const Rect& theClipRect, const Color& theColor, int theDrawMode, bool fastStretch)
{
	theImage->mDrawn = true;

	CommitBits();

	mRenderInterface->StretchBlt(theImage,theDestRect,theSrcRect,&theClipRect,theColor,theDrawMode,fastStretch);
}

void RenderImage::BltMatrix(Image* theImage, float x, float y, const SexyMatrix3 &theMatrix, const Rect& theClipRect, const Color& theColor, int theDrawMode, const Rect &theSrcRect, bool blend)
{
	theImage->mDrawn = true;

	mRenderInterface->BltTransformed(theImage,&theClipRect,theColor,theDrawMode,theSrcRect,theMatrix,blend,x,y,true);
}

void RenderImage::BltMatrix(Image* theImage, float x, float y, const SexyMatrix3 &theMatrix, const Rect* theClipRect, const Color& theColor, int theDrawMode, const Rect &theSrcRect, bool blend)
{
	theImage->mDrawn = true;

	mRenderInterface->BltTransformed(theImage,theClipRect,theColor,theDrawMode,theSrcRect,theMatrix,blend,x,y,true);
}

void RenderImage::BltTrianglesTex(Image *theTexture, const TriVertex theVertices[][3], int theNumTriangles, [[maybe_unused]] const Rect& theClipRect, const Color &theColor, int theDrawMode, float tx, float ty, bool blend)
{
	theTexture->mDrawn = true;

	mRenderInterface->DrawTrianglesTex(theVertices,theNumTriangles,theColor,theDrawMode,theTexture,tx,ty,blend);
}

void RenderImage::BltTrianglesTexMixed(Image *theTexture, const TriVertex theVertices[][3], int theNumTriangles, [[maybe_unused]] const Rect& theClipRect, const Color &theColor, const uint8_t* theDrawModes, float tx, float ty, bool blend)
{
	theTexture->mDrawn = true;

	mRenderInterface->DrawTrianglesTexMixed(theVertices,theNumTriangles,theColor,theTexture,theDrawModes,tx,ty,blend);
}

void RenderImage::BltMirror(Image* theImage, int theX, int theY, const Rect& theSrcRect, const Color& theColor, int theDrawMode, bool linearFilter)
{
	DBG_ASSERTE((theColor.mRed >= 0) && (theColor.mRed <= 255));
	DBG_ASSERTE((theColor.mGreen >= 0) && (theColor.mGreen <= 255));
	DBG_ASSERTE((theColor.mBlue >= 0) && (theColor.mBlue <= 255));
	DBG_ASSERTE((theColor.mAlpha >= 0) && (theColor.mAlpha <= 255));

	CommitBits();

	mRenderInterface->BltMirror(theImage,theX,theY,theSrcRect,theColor,theDrawMode,linearFilter);
}

void RenderImage::StretchBltMirror(Image* theImage, const Rect& theDestRectOrig, const Rect& theSrcRect, const Rect& theClipRect, const Color& theColor, int theDrawMode, bool fastStretch)
{
	theImage->mDrawn = true;

	CommitBits();

	mRenderInterface->StretchBlt(theImage,theDestRectOrig,theSrcRect,&theClipRect,theColor,theDrawMode,fastStretch,true);
}
