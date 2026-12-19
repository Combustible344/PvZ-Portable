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

#ifndef PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERTYPES_H
#define PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERTYPES_H

#include "Common.h"
#include "graphics/TriVertex.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace Sexy
{

/*
 * Backend-neutral rendering vocabulary shared by the render front end and all
 * graphics backends. Nothing in this header (or in RenderBackend.h) depends on
 * OpenGL, Vulkan or any other graphics API.
 */

enum class RenderBackendKind
{
	Auto,
	OpenGL,
	Vulkan,
	Direct3D11
};

enum class RenderBlendMode
{
	Normal,
	Additive
};

enum class RenderPrimitiveType
{
	Triangles,
	TriangleStrip,
	TriangleFan,
	LineStrip
};

// A GPU texture handle. Zero is never a valid handle.
using RenderTextureHandle = uint64_t;

// Vertex layout used by every backend. Colors are normalized RGBA8 bytes.
struct RenderVertex
{
	float sx;
	float sy;
	float additive;	// mixed-blend draw mode: 0 = normal, 1 = additive
	uint32_t color;	// R, G, B, A in memory byte order
	float tu;
	float tv;
};

struct VertexList
{
	enum { MAX_STACK_VERTS = 100 };
	RenderVertex mStackVerts[MAX_STACK_VERTS];
	RenderVertex* mVerts;
	int mSize;
	int mCapacity;

	typedef int size_type;

	VertexList() : mVerts(mStackVerts), mSize(0), mCapacity(MAX_STACK_VERTS) { }
	VertexList(const VertexList& theList) : mVerts(mStackVerts), mSize(0), mCapacity(MAX_STACK_VERTS)
	{
		reserve(theList.mSize);
		mSize = theList.mSize;
		memcpy(mVerts, theList.mVerts, mSize * sizeof(mVerts[0]));
	}

	~VertexList()
	{
		if (mVerts != mStackVerts)
			delete[] mVerts;
	}

	void reserve(int theCapacity)
	{
		if (mCapacity < theCapacity)
		{
			mCapacity = theCapacity;
			RenderVertex* aNewList = new RenderVertex[theCapacity];
			memcpy(aNewList, mVerts, mSize * sizeof(mVerts[0]));
			if (mVerts != mStackVerts)
				delete[] mVerts;

			mVerts = aNewList;
		}
	}

	void push_back(const RenderVertex& theVert)
	{
		if (mSize == mCapacity)
			reserve(mCapacity * 2);

		mVerts[mSize++] = theVert;
	}

	void operator=(const VertexList& theList)
	{
		reserve(theList.mSize);
		mSize = theList.mSize;
		memcpy(mVerts, theList.mVerts, mSize * sizeof(mVerts[0]));
	}

	RenderVertex& operator[](int thePos)
	{
		return mVerts[thePos];
	}

	int size() { return mSize; }
	void clear() { mSize = 0; }
};

// State attached to a single draw command. Backends translate this into their
// native pipeline state; the render front end never compares API enum values.
struct RenderDrawState
{
	RenderTextureHandle texture = 0;
	RenderBlendMode blend = RenderBlendMode::Normal;
	bool useTexture = false;
	bool mixedBlend = false;
	bool linearFilter = false;
	bool clampUv = true;
	float uvBounds[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
};

struct RenderDrawCommand
{
	RenderPrimitiveType primitive = RenderPrimitiveType::Triangles;
	uint32_t firstVertex = 0;
	uint32_t vertexCount = 0;
	RenderDrawState state;
};

struct RenderBackendCapabilities
{
	int maxTextureSize = 0;
	uint32_t supportedPixelFormats = 0;
	bool supportsMixedBlend = false;
};

// Convert between the engine's ARGB word layout and the RGBA byte layout used
// by textures and vertex colors. Both helpers keep the result in host order.
inline uint32_t ArgbToRgba(uint32_t argb) noexcept
{
	uint32_t abgr = (argb & 0xFF00FF00u)
		| ((argb >> 16) & 0x000000FFu)
		| ((argb << 16) & 0x00FF0000u);
	return ToLE32(abgr);
}

inline uint32_t RgbaToArgb(uint32_t rgba) noexcept
{
	uint32_t abgr = FromLE32(rgba);
	return (abgr & 0xFF00FF00u)
		| ((abgr >> 16) & 0x000000FFu)
		| ((abgr << 16) & 0x00FF0000u);
}

inline uint32_t GetColorFromTriVertex(const TriVertex& v, uint32_t fallback) noexcept
{
	return v.color ? ArgbToRgba(v.color) : fallback;
}

}

#endif // PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERTYPES_H
