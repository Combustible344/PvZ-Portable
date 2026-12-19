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

#define GLAD_GLES2_IMPLEMENTATION
#include "graphics/backends/opengl/GLPlatform.h"

#include "graphics/backends/opengl/GLBackend.h"
#include "graphics/RenderTypes.h"
#include "platform/Platform.h"
#include "SexyAppBase.h"
#include "misc/Log.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB 0x8DB9 // Not in GLES 2.0 headers, but needed to disable sRGB on Windows.
#endif

using namespace Sexy;

bool gDesktopGLFallback = false;

void Sexy::SetDesktopGLFallback(bool theFallback)
{
	gDesktopGLFallback = theFallback;
}

namespace
{

struct GLTextureFormat
{
	GLint internalFormat;
	GLenum format;
	GLenum type;
};

bool GetGLTextureFormat(PixelFormat theFormat, GLTextureFormat& out)
{
	switch (theFormat)
	{
	case PixelFormat_A8R8G8B8:
		out = { GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE };
		return true;
	case PixelFormat_A4R4G4B4:
		out = { GL_RGBA, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4 };
		return true;
	case PixelFormat_R5G6B5:
		out = { GL_RGB, GL_RGB, GL_UNSIGNED_SHORT_5_6_5 };
		return true;
	case PixelFormat_Palette8:
		out = { GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE };
		return true;
	case PixelFormat_Unknown:
	default:
		return false;
	}
}

// Unified GLSL body; VERT_IN / V2F / FRAG_OUT / TEX2D macros from GLPlatform.h.
constexpr const char* SHADER_CODE = R"DELIMITER(
V2F vec4 v_color;
V2F vec2 v_uv;
V2F float v_additive;

#ifdef VERTEX
	uniform mat4 u_viewProj;
	VERT_IN vec3 a_position;
	VERT_IN vec4 a_color;
	VERT_IN vec2 a_uv;
	void main() {
		v_color = a_color;
		v_uv = a_uv;
		v_additive = a_position.z;
		gl_Position = u_viewProj * vec4(a_position.xy, 0.0, 1.0);
	}
#endif
#ifdef FRAGMENT
	uniform sampler2D u_texture;
	uniform int u_useTexture;
	uniform vec4 u_uvBounds;
	uniform int u_clampUvEnabled;
	uniform int u_mixedBlend;
	void main() {
		vec4 fragColor = v_color;
		if (u_useTexture != 0) {
			vec2 uv = (u_clampUvEnabled != 0) ? clamp(v_uv, u_uvBounds.xy, u_uvBounds.zw) : v_uv;
			fragColor = TEX2D(u_texture, uv) * v_color;
		}
		if (u_mixedBlend != 0) {
			// Premultiplied normal uses the source alpha; additive clears it to keep the destination.
			fragColor.rgb *= fragColor.a;
			if (v_additive != 0.0)
				fragColor.a = 0.0;
		}
		FRAG_OUT = fragColor;
	}
#endif
)DELIMITER";

GLuint ShaderCompile(const char* src, size_t srcLen, GLenum type)
{
	// GLSL ES 1.00 for native ES contexts; GLSL 1.20 for desktop GL fallback.
	const char* versionLine = gDesktopGLFallback
		? "#version 120\n"
		: "#version 100\nprecision mediump float;\n";
	const char* macros = (type == GL_VERTEX_SHADER)
		? GLSL_VERT_MACROS "#define VERTEX\n"
		: GLSL_FRAG_MACROS "#define FRAGMENT\n";

	const GLchar* strings[3] = { versionLine, macros, src };
	GLint lengths[3] = { static_cast<GLint>(strlen(versionLine)), static_cast<GLint>(strlen(macros)), static_cast<GLint>(srcLen) };

	GLuint shader = glCreateShader(type);
	glShaderSource(shader, 3, strings, lengths);
	glCompileShader(shader);

	GLint ok;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		GLint logLen;
		glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
		char* log = (char*)malloc(logLen > 0 ? logLen : 1);
		if (logLen > 0)
			glGetShaderInfoLog(shader, logLen, &logLen, log);
		else
			log[0] = '\0';
		Sexy::LogInfoLn("Shader error: {}\n{}{}{}", log, strings[0], strings[1], strings[2]);
		free(log);
		glDeleteShader(shader);
		if (gSexyAppBase != nullptr)
			gSexyAppBase->Shutdown();
		else
			exit(1);
		return 0;
	}
	return shader;
}

GLuint ShaderLoad(const char* src)
{
	GLuint vert = ShaderCompile(src, strlen(src), GL_VERTEX_SHADER);
	GLuint frag = ShaderCompile(src, strlen(src), GL_FRAGMENT_SHADER);
	if (vert == 0 || frag == 0)
	{
		if (vert != 0)
			glDeleteShader(vert);
		if (frag != 0)
			glDeleteShader(frag);
		return 0;
	}

	GLuint prog = glCreateProgram();
	glAttachShader(prog, vert);
	glAttachShader(prog, frag);

	const char* attribs[] = { "a_position", "a_color", "a_uv" };
	for (int i = 0; i < 3; i++)
		glBindAttribLocation(prog, i, attribs[i]);

	glLinkProgram(prog);
	glDeleteShader(vert);
	glDeleteShader(frag);

	GLint linked;
	glGetProgramiv(prog, GL_LINK_STATUS, &linked);
	if (!linked)
	{
		GLint logLen;
		glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &logLen);
		char* log = (char*)malloc(logLen > 0 ? logLen : 1);
		if (logLen > 0)
			glGetProgramInfoLog(prog, logLen, &logLen, log);
		else
			log[0] = '\0';
		Sexy::LogInfoLn("Program link error: {}", log);
		free(log);
		glDeleteProgram(prog);
		if (gSexyAppBase != nullptr)
			gSexyAppBase->Shutdown();
		else
			exit(1);
		return 0;
	}
	return prog;
}

// Orthographic projection
void MakeOrthoMatrix(float l, float r, float b, float t, float n, float f, float* m)
{
	m[0]  = 2.0f / (r - l);  m[1]  = 0;                m[2]  = 0;                 m[3]  = 0;
	m[4]  = 0;                m[5]  = 2.0f / (t - b);   m[6]  = 0;                 m[7]  = 0;
	m[8]  = 0;                m[9]  = 0;                 m[10] = -2.0f / (f - n);   m[11] = 0;
	m[12] = -(r+l)/(r-l);    m[13] = -(t+b)/(t-b);     m[14] = -(f+n)/(f-n);      m[15] = 1;
}

GLenum GLPrimitive(RenderPrimitiveType theType)
{
	switch (theType)
	{
	case RenderPrimitiveType::Triangles: return GL_TRIANGLES;
	case RenderPrimitiveType::TriangleStrip: return GL_TRIANGLE_STRIP;
	case RenderPrimitiveType::TriangleFan: return GL_TRIANGLE_FAN;
	case RenderPrimitiveType::LineStrip: return GL_LINE_STRIP;
	}
	return GL_TRIANGLES;
}

}

struct GLBackend::Impl
{
	GLuint program = 0;
	GLuint vbo = 0;
	GLint ufViewProjMtx = -1;
	GLint ufTexture = -1;
	GLint ufUseTexture = -1;
	GLint ufUvBounds = -1;
	GLint ufClampUvEnabled = -1;
	GLint ufMixedBlend = -1;

	int maxTextureSize = 0;
	bool initialized = false;

	bool appliedStateValid = false;
	bool appliedTextureValid = false;
	GLuint appliedTexture = 0;
	GLenum appliedBlendSrc = GL_SRC_ALPHA;
	GLenum appliedBlendDst = GL_ONE_MINUS_SRC_ALPHA;
	GLint appliedUseTexture = 0;
	GLint appliedMixedBlend = 0;
	GLint appliedLinearFilter = 0;
	GLint appliedClampUv = 1;
	float appliedUvBounds[4] = {};
};

GLBackend::GLBackend(SexyAppBase* theApp)
	: RenderBackend(theApp), mImpl(std::make_unique<Impl>())
{
}

GLBackend::~GLBackend()
{
	Shutdown();
}

const char* GLBackend::GetName() const
{
	return gDesktopGLFallback ? "OpenGL 2.1 compatibility / GLES 2.0" : "OpenGL ES 2.0 / OpenGL 2.1";
}

RenderBackendCapabilities GLBackend::GetCapabilities() const
{
	RenderBackendCapabilities caps;
	caps.maxTextureSize = mImpl->maxTextureSize;
	caps.supportedPixelFormats = PixelFormat_A8R8G8B8 | PixelFormat_A4R4G4B4 | PixelFormat_R5G6B5 | PixelFormat_Palette8;
	caps.supportsMixedBlend = true;
	return caps;
}

bool GLBackend::Init()
{
	Impl& s = *mImpl;
	PlatformGLInit();

	s.program = ShaderLoad(SHADER_CODE);
	if (s.program == 0)
		return false;
	s.ufViewProjMtx = glGetUniformLocation(s.program, "u_viewProj");
	s.ufTexture = glGetUniformLocation(s.program, "u_texture");
	s.ufUseTexture = glGetUniformLocation(s.program, "u_useTexture");
	s.ufUvBounds = glGetUniformLocation(s.program, "u_uvBounds");
	s.ufClampUvEnabled = glGetUniformLocation(s.program, "u_clampUvEnabled");
	s.ufMixedBlend = glGetUniformLocation(s.program, "u_mixedBlend");

	glGenBuffers(1, &s.vbo);
	glBindBuffer(GL_ARRAY_BUFFER, s.vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(RenderVertex) * 16384, nullptr, GL_DYNAMIC_DRAW);

	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(RenderVertex), (const void*)offsetof(RenderVertex, sx));
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(RenderVertex), (const void*)offsetof(RenderVertex, color));
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(RenderVertex), (const void*)offsetof(RenderVertex, tu));
	glEnableVertexAttribArray(2);

	GLint aMaxSize = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &aMaxSize);
	s.maxTextureSize = aMaxSize;

	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);

	glUseProgram(s.program);
	float ortho[16];
	MakeOrthoMatrix(0, (float)mApp->mWidth, (float)mApp->mHeight, 0, -10, 10, ortho);
	glUniformMatrix4fv(s.ufViewProjMtx, 1, GL_FALSE, ortho);
	glUniform1i(s.ufTexture, 0);
	glUniform1i(s.ufClampUvEnabled, 1);
	glUniform1i(s.ufMixedBlend, 0);

	s.appliedStateValid = false;
	s.appliedTextureValid = false;

	glEnable(GL_BLEND);
	glDisable(GL_DITHER);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_FRAMEBUFFER_SRGB); // Prevent double gamma correction (already sRGB passthrough)
	glGetError(); // clear GL_INVALID_ENUM on pure GLES implementations
	glActiveTexture(GL_TEXTURE0);

	s.initialized = true;
	return true;
}

void GLBackend::Shutdown()
{
	if (!mImpl)
		return;
	Impl& s = *mImpl;
	if (s.vbo != 0)
	{
		glDeleteBuffers(1, &s.vbo);
		s.vbo = 0;
	}
	if (s.program != 0)
	{
		glDeleteProgram(s.program);
		s.program = 0;
	}
	s.initialized = false;
	s.appliedStateValid = false;
	s.appliedTextureValid = false;
}

RenderTextureHandle GLBackend::CreateTexture(int theWidth, int theHeight, PixelFormat theFormat, bool theRepeat)
{
	GLTextureFormat fmt;
	if (!GetGLTextureFormat(theFormat, fmt))
		return 0;

	GLuint texture = 0;
	glGenTextures(1, &texture);
	if (texture == 0)
		return 0;
	glBindTexture(GL_TEXTURE_2D, texture);
	GLint wrap = theRepeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, fmt.internalFormat, theWidth, theHeight, 0, fmt.format, fmt.type, nullptr);
	mImpl->appliedTextureValid = false;
	return (RenderTextureHandle)texture;
}

void GLBackend::UploadTexture(RenderTextureHandle theTexture, int theWidth, int theHeight,
	const void* thePixels, PixelFormat theFormat)
{
	GLTextureFormat fmt;
	if (theTexture == 0 || thePixels == nullptr || !GetGLTextureFormat(theFormat, fmt))
		return;
	GLuint texture = (GLuint)theTexture;
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, theWidth, theHeight, fmt.format, fmt.type, thePixels);
	mImpl->appliedTextureValid = false;
}

void GLBackend::DestroyTexture(RenderTextureHandle theTexture)
{
	if (theTexture == 0)
		return;
	GLuint texture = (GLuint)theTexture;
	glDeleteTextures(1, &texture);
	mImpl->appliedTextureValid = false;
}

bool GLBackend::ReadTexture(RenderTextureHandle theTexture, int theX, int theY, int theWidth, int theHeight, void* theRGBA)
{
	if (theTexture == 0 || theRGBA == nullptr)
		return false;

	GLuint texture = (GLuint)theTexture;
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture);

	// FBO readback (ES 2.0 has no glGetTexImage)
	GLuint fbo = 0;
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);

	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
	{
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glDeleteFramebuffers(1, &fbo);
		mImpl->appliedTextureValid = false;
		return false;
	}

	glReadPixels(theX, theY, theWidth, theHeight, GL_RGBA, GL_UNSIGNED_BYTE, theRGBA);

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glDeleteFramebuffers(1, &fbo);
	mImpl->appliedTextureValid = false;
	return true;
}

void GLBackend::SetViewport(int theX, int theY, int theWidth, int theHeight)
{
	glViewport(theX, theY, theWidth, theHeight);
}

void GLBackend::ApplyState(const RenderDrawState& state)
{
	Impl& s = *mImpl;
	GLenum src = GL_SRC_ALPHA;
	GLenum dst = GL_ONE_MINUS_SRC_ALPHA;
	if (state.mixedBlend)
	{
		src = GL_ONE;
		dst = GL_ONE_MINUS_SRC_ALPHA;
	}
	else if (state.blend == RenderBlendMode::Additive)
	{
		dst = GL_ONE;
	}

	if (!s.appliedStateValid || s.appliedBlendSrc != src || s.appliedBlendDst != dst)
	{
		glBlendFunc(src, dst);
		s.appliedBlendSrc = src;
		s.appliedBlendDst = dst;
	}

	const GLint useTexture = state.useTexture ? 1 : 0;
	if (!s.appliedStateValid || s.appliedUseTexture != useTexture)
	{
		glUniform1i(s.ufUseTexture, useTexture);
		s.appliedUseTexture = useTexture;
	}

	const GLint mixedBlend = state.mixedBlend ? 1 : 0;
	if (!s.appliedStateValid || s.appliedMixedBlend != mixedBlend)
	{
		glUniform1i(s.ufMixedBlend, mixedBlend);
		s.appliedMixedBlend = mixedBlend;
	}

	if (!s.appliedStateValid || s.appliedClampUv != (state.clampUv ? 1 : 0))
	{
		s.appliedClampUv = state.clampUv ? 1 : 0;
		glUniform1i(s.ufClampUvEnabled, s.appliedClampUv);
	}
	if (!s.appliedStateValid || memcmp(s.appliedUvBounds, state.uvBounds, sizeof(state.uvBounds)) != 0)
	{
		memcpy(s.appliedUvBounds, state.uvBounds, sizeof(state.uvBounds));
		glUniform4fv(s.ufUvBounds, 1, state.uvBounds);
	}

	if (state.useTexture)
	{
		GLuint texture = (GLuint)state.texture;
		const GLint linearFilter = state.linearFilter ? 1 : 0;
		const bool textureChanged = !s.appliedTextureValid || s.appliedTexture != texture;
		if (textureChanged)
		{
			glBindTexture(GL_TEXTURE_2D, texture);
			s.appliedTexture = texture;
		}
		if (textureChanged || s.appliedLinearFilter != linearFilter)
		{
			GLint filter = linearFilter ? GL_LINEAR : GL_NEAREST;
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
			s.appliedLinearFilter = linearFilter;
		}
		s.appliedTextureValid = true;
	}

	s.appliedStateValid = true;
}

void GLBackend::Submit(const RenderVertex* theVertices, uint32_t theVertexCount,
	const RenderDrawCommand* theCommands, uint32_t theCommandCount)
{
	Impl& s = *mImpl;
	if (!s.initialized || theVertexCount == 0 || theCommandCount == 0)
		return;

	glBindBuffer(GL_ARRAY_BUFFER, s.vbo);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(RenderVertex) * theVertexCount), theVertices, GL_DYNAMIC_DRAW);
	glActiveTexture(GL_TEXTURE0);
	for (uint32_t i = 0; i < theCommandCount; i++)
	{
		const RenderDrawCommand& command = theCommands[i];
		if (command.vertexCount == 0)
			continue;
		ApplyState(command.state);
		glDrawArrays(GLPrimitive(command.primitive), (GLint)command.firstVertex, (GLsizei)command.vertexCount);
	}
}

void GLBackend::Present()
{
	if (!mApp)
		return;
#ifdef __SWITCH__
	eglSwapBuffers(mApp->mWindow, mApp->mSurface);
#else
	if (GetPlatform() != nullptr)
		GetPlatform()->SwapOpenGLBuffers();
#endif
#ifndef __EMSCRIPTEN__
	// Clear back buffer after swap (content undefined)
	glClear(GL_COLOR_BUFFER_BIT);
#endif
}
