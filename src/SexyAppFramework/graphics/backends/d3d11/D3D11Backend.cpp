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

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>

#include "graphics/backends/d3d11/D3D11Backend.h"
#include "graphics/RenderTypes.h"
#include "SexyAppBase.h"
#include "misc/Log.h"
#include "platform/Platform.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

using namespace Sexy;

namespace
{


#if defined(_MSC_VER)
#define PVZP_IID_ID3D11Texture2D __uuidof(ID3D11Texture2D)
#else
#define PVZP_IID_ID3D11Texture2D IID_ID3D11Texture2D
#endif

template<class T>
void SafeRelease(T*& thePointer)
{
	if (thePointer != nullptr)
	{
		thePointer->Release();
		thePointer = nullptr;
	}
}

constexpr UINT kInitialVertexCapacity = 16384;

// Must match D3D11DrawConstants and the cbuffer in the HLSL source below.
struct D3D11DrawConstants
{
	float viewProj[16];
	float uvBounds[4];
	int32_t useTexture;
	int32_t clampUvEnabled;
	int32_t mixedBlend;
	int32_t padding;
};
static_assert(sizeof(D3D11DrawConstants) == 96, "Constant buffer layout must match the HLSL cbuffer");
static_assert(sizeof(RenderVertex) == 24, "RenderVertex layout must match the D3D11 input layout");

const char* const kShaderSource = R"HLSL(
cbuffer DrawConstants : register(b0)
{
	column_major float4x4 u_viewProj;
	float4 u_uvBounds;
	int u_useTexture;
	int u_clampUvEnabled;
	int u_mixedBlend;
	int u_padding;
};

Texture2D u_texture : register(t0);
SamplerState u_sampler : register(s0);

struct VSInput
{
	float3 position : POSITION;
	float4 color : COLOR0;
	float2 uv : TEXCOORD0;
};

struct VSOutput
{
	float4 position : SV_POSITION;
	float4 color : COLOR0;
	float2 uv : TEXCOORD0;
	float additive : TEXCOORD1;
};

VSOutput VSMain(VSInput input)
{
	VSOutput output;
	output.position = mul(u_viewProj, float4(input.position.xy, 0.0, 1.0));
	output.color = input.color;
	output.uv = input.uv;
	output.additive = input.position.z;
	return output;
}

float4 PSMain(VSOutput input) : SV_TARGET
{
	float4 fragColor = input.color;
	if (u_useTexture != 0)
	{
		float2 uv = (u_clampUvEnabled != 0) ? clamp(input.uv, u_uvBounds.xy, u_uvBounds.zw) : input.uv;
		fragColor = u_texture.Sample(u_sampler, uv) * input.color;
	}
	if (u_mixedBlend != 0)
	{
		// Premultiplied normal uses the source alpha; additive clears it to
		// keep the destination. Mirrors the OpenGL/Vulkan shaders.
		fragColor.rgb *= fragColor.a;
		if (input.additive != 0.0)
			fragColor.a = 0.0;
	}
	return fragColor;
}
)HLSL";

// Column-major matrix matching the GL/Vulkan backends' projection and
// HLSL's column_major cbuffer declaration.
void MakeOrthoMatrix(float l, float r, float b, float t, float n, float f, float* m)
{
	m[0]  = 2.0f / (r - l);  m[1]  = 0;                m[2]  = 0;                 m[3]  = 0;
	m[4]  = 0;                m[5]  = 2.0f / (t - b);   m[6]  = 0;                 m[7]  = 0;
	m[8]  = 0;                m[9]  = 0;                 m[10] = -2.0f / (f - n);   m[11] = 0;
	m[12] = -(r + l) / (r - l); m[13] = -(t + b) / (t - b); m[14] = -(f + n) / (f - n); m[15] = 1;
}

DXGI_FORMAT ToDXGIFormat(PixelFormat theFormat)
{
	switch (theFormat)
	{
	case PixelFormat_A8R8G8B8:
	case PixelFormat_Palette8:
		return DXGI_FORMAT_R8G8B8A8_UNORM;
	case PixelFormat_A4R4G4B4:
		return DXGI_FORMAT_B4G4R4A4_UNORM;
	case PixelFormat_R5G6B5:
		return DXGI_FORMAT_B5G6R5_UNORM;
	default:
		return DXGI_FORMAT_UNKNOWN;
	}
}

UINT BytesPerPixel(PixelFormat theFormat)
{
	switch (theFormat)
	{
	case PixelFormat_A4R4G4B4:
	case PixelFormat_R5G6B5:
		return 2;
	case PixelFormat_A8R8G8B8:
	case PixelFormat_Palette8:
		return 4;
	default:
		return 0;
	}
}

bool HasTextureSupport(ID3D11Device* theDevice, DXGI_FORMAT theFormat)
{
	UINT aSupport = 0;
	if (theDevice == nullptr || FAILED(theDevice->CheckFormatSupport(theFormat, &aSupport)))
		return false;
	const UINT aRequired = D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
	return (aSupport & aRequired) == aRequired;
}

bool CompileD3DShader(decltype(&D3DCompile) theCompile, const char* theSource, const char* theEntry, const char* theProfile, ID3DBlob** theBlob)
{
	ID3DBlob* aErrors = nullptr;
	const HRESULT aResult = theCompile(theSource, strlen(theSource), "pvz_render.hlsl", nullptr, nullptr,
		theEntry, theProfile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, theBlob, &aErrors);

	if (FAILED(aResult) || *theBlob == nullptr)
	{
		if (aErrors != nullptr)
		{
			const std::string aMessage((const char*)aErrors->GetBufferPointer(), aErrors->GetBufferSize());
			LogErrorLn("D3D11 shader {} compilation failed (0x{:08x}): {}", theProfile, (unsigned)aResult, aMessage);
			SafeRelease(aErrors);
		}
		else
		{
			LogErrorLn("D3D11 shader {} compilation failed (0x{:08x})", theProfile, (unsigned)aResult);
		}
		SafeRelease(*theBlob);
		return false;
	}

	SafeRelease(aErrors);
	return true;
}

bool GetWindowPixelSize(SexyAppBase* theApp, int& theWidth, int& theHeight)
{
	theWidth = 0;
	theHeight = 0;
	if (theApp == nullptr)
		return false;

	if (GetPlatform() != nullptr)
		GetPlatform()->GetDrawableSize(theWidth, theHeight);
	if (theWidth <= 0 || theHeight <= 0)
	{
		theWidth = theApp->mWidth;
		theHeight = theApp->mHeight;
	}
	return theWidth > 0 && theHeight > 0;
}

}

struct D3D11Backend::Impl
{
	struct TextureResource
	{
		ID3D11Texture2D* texture = nullptr;
		ID3D11ShaderResourceView* view = nullptr;
		PixelFormat format = PixelFormat_Unknown;
		int width = 0;
		int height = 0;
		bool repeat = false;
	};

	SexyAppBase* app = nullptr;
	HMODULE compilerModule = nullptr;
	ID3D11Device* device = nullptr;
	ID3D11DeviceContext* context = nullptr;
	IDXGISwapChain* swapChain = nullptr;
	ID3D11RenderTargetView* renderTargetView = nullptr;

	ID3D11VertexShader* vertexShader = nullptr;
	ID3D11PixelShader* pixelShader = nullptr;
	ID3D11InputLayout* inputLayout = nullptr;
	ID3D11RasterizerState* rasterizerState = nullptr;
	ID3D11BlendState* blendStates[3] = {};
	ID3D11SamplerState* samplerStates[2][2] = {}; // [linearFilter][repeat]

	ID3D11Buffer* vertexBuffer = nullptr;
	UINT vertexCapacity = 0;
	ID3D11Buffer* constantBuffer = nullptr;
	ID3D11Texture2D* whiteTexture = nullptr;
	ID3D11ShaderResourceView* whiteView = nullptr;

	std::unordered_map<RenderTextureHandle, TextureResource> textures;
	RenderTextureHandle nextTextureHandle = 1;
	std::vector<uint16_t> swizzleScratch;

	float ortho[16] = {};
	std::string backendName = "Direct3D 11";
	int maxTextureSize = 0;
	uint32_t supportedPixelFormats = 0;
	int swapchainWidth = 0;
	int swapchainHeight = 0;
	D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_10_0;
	bool initialized = false;
	UINT presentSyncInterval = 1;

	int currentBlend = -1;
	int currentTopology = -1;
	int currentSampler = -1;
	ID3D11ShaderResourceView* currentView = nullptr;

	bool CreateSwapchainView()
	{
		ID3D11Texture2D* aBackBuffer = nullptr;
		HRESULT aResult = swapChain->GetBuffer(0, PVZP_IID_ID3D11Texture2D, reinterpret_cast<void**>(&aBackBuffer));
		if (FAILED(aResult) || aBackBuffer == nullptr)
		{
			LogErrorLn("D3D11: failed to get the swapchain back buffer (0x{:08x})", (unsigned)aResult);
			return false;
		}

		aResult = device->CreateRenderTargetView(aBackBuffer, nullptr, &renderTargetView);
		aBackBuffer->Release();
		if (FAILED(aResult) || renderTargetView == nullptr)
		{
			LogErrorLn("D3D11: failed to create the render target view (0x{:08x})", (unsigned)aResult);
			return false;
		}
		return true;
	}

	bool ResizeSwapchain(int theWidth, int theHeight)
	{
		if (swapChain == nullptr || context == nullptr || device == nullptr)
			return false;

		context->OMSetRenderTargets(0, nullptr, nullptr);
		SafeRelease(renderTargetView);

		const HRESULT aResult = swapChain->ResizeBuffers(0, (UINT)theWidth, (UINT)theHeight, DXGI_FORMAT_UNKNOWN, 0);
		if (FAILED(aResult))
		{
			LogErrorLn("D3D11: failed to resize the swapchain to {}x{} (0x{:08x})", theWidth, theHeight, (unsigned)aResult);
			return false;
		}

		swapchainWidth = theWidth;
		swapchainHeight = theHeight;
		if (!CreateSwapchainView())
			return false;

		ID3D11RenderTargetView* aView = renderTargetView;
		context->OMSetRenderTargets(1, &aView, nullptr);

		D3D11_VIEWPORT aViewport = {};
		aViewport.TopLeftX = 0.0f;
		aViewport.TopLeftY = 0.0f;
		aViewport.Width = (float)theWidth;
		aViewport.Height = (float)theHeight;
		aViewport.MinDepth = 0.0f;
		aViewport.MaxDepth = 1.0f;
		context->RSSetViewports(1, &aViewport);

		D3D11_RECT aScissor = { 0, 0, theWidth, theHeight };
		context->RSSetScissorRects(1, &aScissor);

		const float aClearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		context->ClearRenderTargetView(renderTargetView, aClearColor);
		return true;
	}

	bool EnsureSwapchainSize()
	{
		if (swapChain == nullptr)
			return false;
		int aWidth = 0;
		int aHeight = 0;
		if (!GetWindowPixelSize(app, aWidth, aHeight))
			return true;
		if (aWidth == swapchainWidth && aHeight == swapchainHeight)
			return true;
		return ResizeSwapchain(aWidth, aHeight);
	}

	bool EnsureVertexCapacity(UINT theVertexCount)
	{
		if (vertexBuffer != nullptr && vertexCapacity >= theVertexCount)
			return true;
		if (device == nullptr)
			return false;

		const UINT aCapacity = std::max(theVertexCount, kInitialVertexCapacity);
		D3D11_BUFFER_DESC aDesc = {};
		aDesc.ByteWidth = aCapacity * (UINT)sizeof(RenderVertex);
		aDesc.Usage = D3D11_USAGE_DYNAMIC;
		aDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		aDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

		ID3D11Buffer* aNewBuffer = nullptr;
		const HRESULT aResult = device->CreateBuffer(&aDesc, nullptr, &aNewBuffer);
		if (FAILED(aResult) || aNewBuffer == nullptr)
		{
			LogErrorLn("D3D11: failed to create a vertex buffer with {} vertices (0x{:08x})", aCapacity, (unsigned)aResult);
			return false;
		}

		SafeRelease(vertexBuffer);
		vertexBuffer = aNewBuffer;
		vertexCapacity = aCapacity;
		return true;
	}

	void ReleaseTextures()
	{
		for (auto& aPair : textures)
		{
			SafeRelease(aPair.second.view);
			SafeRelease(aPair.second.texture);
		}
		textures.clear();
		currentView = nullptr;
		currentSampler = -1;
	}

	void ReleaseAll()
	{
		if (context != nullptr)
		{
			context->ClearState();
			context->Flush();
		}

		ReleaseTextures();

		SafeRelease(whiteView);
		SafeRelease(whiteTexture);

		SafeRelease(vertexBuffer);
		SafeRelease(constantBuffer);
		vertexCapacity = 0;

		SafeRelease(blendStates[0]);
		SafeRelease(blendStates[1]);
		SafeRelease(blendStates[2]);
		SafeRelease(rasterizerState);
		for (int i = 0; i < 2; i++)
		{
			for (int j = 0; j < 2; j++)
				SafeRelease(samplerStates[i][j]);
		}

		SafeRelease(inputLayout);
		SafeRelease(vertexShader);
		SafeRelease(pixelShader);

		SafeRelease(renderTargetView);
		SafeRelease(swapChain);
		SafeRelease(context);
		SafeRelease(device);
		if (compilerModule != nullptr)
		{
			FreeLibrary(compilerModule);
			compilerModule = nullptr;
		}

		initialized = false;
		swapchainWidth = 0;
		swapchainHeight = 0;
		featureLevel = D3D_FEATURE_LEVEL_10_0;
		maxTextureSize = 0;
		supportedPixelFormats = 0;
		backendName = "Direct3D 11";
		currentBlend = -1;
		currentTopology = -1;
		currentSampler = -1;
		currentView = nullptr;
		nextTextureHandle = 1;
		swizzleScratch.clear();
	}
};

D3D11Backend::D3D11Backend(SexyAppBase* theApp)
	: RenderBackend(theApp), mImpl(std::make_unique<Impl>())
{
}

D3D11Backend::~D3D11Backend()
{
	Shutdown();
}

const char* D3D11Backend::GetName() const
{
	return mImpl != nullptr ? mImpl->backendName.c_str() : "Direct3D 11";
}

RenderBackendCapabilities D3D11Backend::GetCapabilities() const
{
	RenderBackendCapabilities aCaps;
	if (mImpl != nullptr)
	{
		aCaps.maxTextureSize = mImpl->maxTextureSize;
		aCaps.supportedPixelFormats = mImpl->supportedPixelFormats;
		aCaps.supportsMixedBlend = true;
	}
	return aCaps;
}

bool D3D11Backend::Init()
{
	Impl& s = *mImpl;
	if (s.initialized)
		return true;
	if (const char* aVsync = std::getenv("PVZP_D3D11_VSYNC"); aVsync != nullptr)
		s.presentSyncInterval = (std::strcmp(aVsync, "0") == 0 || std::strcmp(aVsync, "off") == 0
			|| std::strcmp(aVsync, "false") == 0) ? 0 : 1;
	if (mApp == nullptr || GetPlatform() == nullptr || !GetPlatform()->HasWindow())
	{
		LogErrorLn("D3D11: no platform window available");
		return false;
	}

	HWND aHwnd = static_cast<HWND>(GetPlatform()->GetNativeWindowHandle());
	if (aHwnd == nullptr)
	{
		LogErrorLn("D3D11: platform window has no Win32 HWND");
		return false;
	}

	int aWidth = 0;
	int aHeight = 0;
	if (!GetWindowPixelSize(mApp, aWidth, aHeight))
	{
		LogErrorLn("D3D11: invalid window client size");
		return false;
	}

	DXGI_SWAP_CHAIN_DESC aSwapchainDesc = {};
	aSwapchainDesc.BufferDesc.Width = (UINT)aWidth;
	aSwapchainDesc.BufferDesc.Height = (UINT)aHeight;
	aSwapchainDesc.BufferDesc.RefreshRate.Numerator = 60;
	aSwapchainDesc.BufferDesc.RefreshRate.Denominator = 1;
	aSwapchainDesc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	aSwapchainDesc.SampleDesc.Count = 1;
	aSwapchainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	aSwapchainDesc.BufferCount = 1;
	aSwapchainDesc.OutputWindow = aHwnd;
	aSwapchainDesc.Windowed = TRUE;
	aSwapchainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

	const D3D_FEATURE_LEVEL aFeatureLevels[] = {
		D3D_FEATURE_LEVEL_11_0,
		D3D_FEATURE_LEVEL_10_1,
		D3D_FEATURE_LEVEL_10_0
	};
	const UINT aDeviceFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

	HRESULT aResult = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, aDeviceFlags,
		aFeatureLevels, (UINT)std::size(aFeatureLevels), D3D11_SDK_VERSION, &aSwapchainDesc,
		&s.swapChain, &s.device, &s.featureLevel, &s.context);
	if (FAILED(aResult))
	{
		LogInfoLn("D3D11: hardware device creation failed (0x{:08x}); trying WARP", (unsigned)aResult);
		SafeRelease(s.swapChain);
		SafeRelease(s.context);
		SafeRelease(s.device);
		aResult = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, aDeviceFlags,
			aFeatureLevels, (UINT)std::size(aFeatureLevels), D3D11_SDK_VERSION, &aSwapchainDesc,
			&s.swapChain, &s.device, &s.featureLevel, &s.context);
	}
	if (FAILED(aResult) || s.device == nullptr || s.context == nullptr || s.swapChain == nullptr)
	{
		LogErrorLn("D3D11: failed to create the device and swapchain (0x{:08x})", (unsigned)aResult);
		s.ReleaseAll();
		return false;
	}

	s.app = mApp;
	s.swapchainWidth = aWidth;
	s.swapchainHeight = aHeight;
	switch (s.featureLevel)
	{
	case D3D_FEATURE_LEVEL_11_0: s.backendName = "Direct3D 11 (feature level 11.0)"; break;
	case D3D_FEATURE_LEVEL_10_1: s.backendName = "Direct3D 11 (feature level 10.1)"; break;
	case D3D_FEATURE_LEVEL_10_0: s.backendName = "Direct3D 11 (feature level 10.0)"; break;
	default: s.backendName = "Direct3D 11"; break;
	}

	if (!s.CreateSwapchainView())
	{
		s.ReleaseAll();
		return false;
	}

	s.compilerModule = LoadLibraryW(L"d3dcompiler_47.dll");
	if (s.compilerModule == nullptr)
	{
		LogErrorLn("D3D11: failed to load d3dcompiler_47.dll (error {})", (unsigned)GetLastError());
		s.ReleaseAll();
		return false;
	}
	auto aCompile = reinterpret_cast<decltype(&D3DCompile)>(reinterpret_cast<void*>(GetProcAddress(s.compilerModule, "D3DCompile")));
	if (aCompile == nullptr)
	{
		LogErrorLn("D3D11: d3dcompiler_47.dll has no D3DCompile entry point");
		s.ReleaseAll();
		return false;
	}

	ID3DBlob* aVertexBlob = nullptr;
	ID3DBlob* aPixelBlob = nullptr;
	if (!CompileD3DShader(aCompile, kShaderSource, "VSMain", "vs_4_0", &aVertexBlob)
		|| !CompileD3DShader(aCompile, kShaderSource, "PSMain", "ps_4_0", &aPixelBlob))
	{
		SafeRelease(aVertexBlob);
		SafeRelease(aPixelBlob);
		s.ReleaseAll();
		return false;
	}

	aResult = s.device->CreateVertexShader(aVertexBlob->GetBufferPointer(), aVertexBlob->GetBufferSize(), nullptr, &s.vertexShader);
	if (SUCCEEDED(aResult))
		aResult = s.device->CreatePixelShader(aPixelBlob->GetBufferPointer(), aPixelBlob->GetBufferSize(), nullptr, &s.pixelShader);
	if (SUCCEEDED(aResult))
	{
		const D3D11_INPUT_ELEMENT_DESC aElements[] = {
			{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, (UINT)offsetof(RenderVertex, sx), D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, (UINT)offsetof(RenderVertex, color), D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, (UINT)offsetof(RenderVertex, tu), D3D11_INPUT_PER_VERTEX_DATA, 0 }
		};
		aResult = s.device->CreateInputLayout(aElements, (UINT)std::size(aElements),
			aVertexBlob->GetBufferPointer(), aVertexBlob->GetBufferSize(), &s.inputLayout);
	}
	SafeRelease(aVertexBlob);
	SafeRelease(aPixelBlob);
	if (FAILED(aResult) || s.vertexShader == nullptr || s.pixelShader == nullptr || s.inputLayout == nullptr)
	{
		LogErrorLn("D3D11: failed to create shaders or input layout (0x{:08x})", (unsigned)aResult);
		s.ReleaseAll();
		return false;
	}

	// Premultiplied-alpha single-pass blend for mixed additive/normal triangles.
	const D3D11_BLEND aBlendSrc[3] = { D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE };
	const D3D11_BLEND aBlendDst[3] = { D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA };
	for (int i = 0; i < 3; i++)
	{
		D3D11_BLEND_DESC aDesc = {};
		aDesc.RenderTarget[0].BlendEnable = TRUE;
		aDesc.RenderTarget[0].SrcBlend = aBlendSrc[i];
		aDesc.RenderTarget[0].DestBlend = aBlendDst[i];
		aDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
		aDesc.RenderTarget[0].SrcBlendAlpha = aBlendSrc[i];
		aDesc.RenderTarget[0].DestBlendAlpha = aBlendDst[i];
		aDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
		aDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		aResult = s.device->CreateBlendState(&aDesc, &s.blendStates[i]);
		if (FAILED(aResult) || s.blendStates[i] == nullptr)
		{
			LogErrorLn("D3D11: failed to create blend state {} (0x{:08x})", i, (unsigned)aResult);
			s.ReleaseAll();
			return false;
		}
	}

	D3D11_RASTERIZER_DESC aRasterizer = {};
	aRasterizer.FillMode = D3D11_FILL_SOLID;
	aRasterizer.CullMode = D3D11_CULL_NONE;
	aRasterizer.FrontCounterClockwise = FALSE;
	aRasterizer.DepthClipEnable = FALSE;
	aRasterizer.ScissorEnable = TRUE;
	aRasterizer.MultisampleEnable = FALSE;
	aRasterizer.AntialiasedLineEnable = FALSE;
	aResult = s.device->CreateRasterizerState(&aRasterizer, &s.rasterizerState);
	if (FAILED(aResult) || s.rasterizerState == nullptr)
	{
		LogErrorLn("D3D11: failed to create rasterizer state (0x{:08x})", (unsigned)aResult);
		s.ReleaseAll();
		return false;
	}

	for (int aLinear = 0; aLinear < 2; aLinear++)
	{
		for (int aRepeat = 0; aRepeat < 2; aRepeat++)
		{
			D3D11_SAMPLER_DESC aDesc = {};
			aDesc.Filter = aLinear ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_POINT;
			aDesc.AddressU = aRepeat ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP;
			aDesc.AddressV = aRepeat ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP;
			aDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			aDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
			aDesc.MinLOD = 0.0f;
			aDesc.MaxLOD = D3D11_FLOAT32_MAX;
			aResult = s.device->CreateSamplerState(&aDesc, &s.samplerStates[aLinear][aRepeat]);
			if (FAILED(aResult) || s.samplerStates[aLinear][aRepeat] == nullptr)
			{
				LogErrorLn("D3D11: failed to create sampler state (0x{:08x})", (unsigned)aResult);
				s.ReleaseAll();
				return false;
			}
		}
	}

	// 1x1 white fallback resource for commands that do not bind a real texture.
	D3D11_TEXTURE2D_DESC aWhiteDesc = {};
	aWhiteDesc.Width = 1;
	aWhiteDesc.Height = 1;
	aWhiteDesc.MipLevels = 1;
	aWhiteDesc.ArraySize = 1;
	aWhiteDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	aWhiteDesc.SampleDesc.Count = 1;
	aWhiteDesc.Usage = D3D11_USAGE_DEFAULT;
	aWhiteDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	aResult = s.device->CreateTexture2D(&aWhiteDesc, nullptr, &s.whiteTexture);
	const uint32_t aWhitePixel = 0xFFFFFFFFu;
	if (SUCCEEDED(aResult))
		s.context->UpdateSubresource(s.whiteTexture, 0, nullptr, &aWhitePixel, 4, 0);
	if (SUCCEEDED(aResult))
		aResult = s.device->CreateShaderResourceView(s.whiteTexture, nullptr, &s.whiteView);
	if (FAILED(aResult) || s.whiteTexture == nullptr || s.whiteView == nullptr)
	{
		LogErrorLn("D3D11: failed to create the fallback texture (0x{:08x})", (unsigned)aResult);
		s.ReleaseAll();
		return false;
	}

	D3D11_BUFFER_DESC aVertexDesc = {};
	aVertexDesc.ByteWidth = kInitialVertexCapacity * (UINT)sizeof(RenderVertex);
	aVertexDesc.Usage = D3D11_USAGE_DYNAMIC;
	aVertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	aVertexDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	aResult = s.device->CreateBuffer(&aVertexDesc, nullptr, &s.vertexBuffer);
	if (FAILED(aResult) || s.vertexBuffer == nullptr)
	{
		LogErrorLn("D3D11: failed to create the initial vertex buffer (0x{:08x})", (unsigned)aResult);
		s.ReleaseAll();
		return false;
	}
	s.vertexCapacity = kInitialVertexCapacity;

	D3D11_BUFFER_DESC aConstantsDesc = {};
	aConstantsDesc.ByteWidth = (UINT)sizeof(D3D11DrawConstants);
	aConstantsDesc.Usage = D3D11_USAGE_DYNAMIC;
	aConstantsDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	aConstantsDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	aResult = s.device->CreateBuffer(&aConstantsDesc, nullptr, &s.constantBuffer);
	if (FAILED(aResult) || s.constantBuffer == nullptr)
	{
		LogErrorLn("D3D11: failed to create the constant buffer (0x{:08x})", (unsigned)aResult);
		s.ReleaseAll();
		return false;
	}

	MakeOrthoMatrix(0.0f, (float)mApp->mWidth, (float)mApp->mHeight, 0.0f, -10.0f, 10.0f, s.ortho);

	s.maxTextureSize = s.featureLevel >= D3D_FEATURE_LEVEL_11_0 ? 16384 : 8192;
	s.supportedPixelFormats = PixelFormat_A8R8G8B8 | PixelFormat_Palette8;
	if (HasTextureSupport(s.device, DXGI_FORMAT_B5G6R5_UNORM))
		s.supportedPixelFormats |= PixelFormat_R5G6B5;
	if (HasTextureSupport(s.device, DXGI_FORMAT_B4G4R4A4_UNORM))
		s.supportedPixelFormats |= PixelFormat_A4R4G4B4;

	ID3D11RenderTargetView* aView = s.renderTargetView;
	s.context->OMSetRenderTargets(1, &aView, nullptr);
	s.context->RSSetState(s.rasterizerState);
	s.context->IASetInputLayout(s.inputLayout);
	s.context->VSSetShader(s.vertexShader, nullptr, 0);
	s.context->PSSetShader(s.pixelShader, nullptr, 0);
	s.context->OMSetBlendState(s.blendStates[0], nullptr, 0xFFFFFFFF);

	D3D11_VIEWPORT aViewport = {};
	aViewport.Width = (float)aWidth;
	aViewport.Height = (float)aHeight;
	aViewport.MaxDepth = 1.0f;
	s.context->RSSetViewports(1, &aViewport);
	D3D11_RECT aScissor = { 0, 0, aWidth, aHeight };
	s.context->RSSetScissorRects(1, &aScissor);

	const float aClearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	s.context->ClearRenderTargetView(s.renderTargetView, aClearColor);

	s.currentBlend = 0;
	s.currentTopology = -1;
	s.currentSampler = -1;
	s.currentView = nullptr;
	s.initialized = true;

	LogInfoLn("D3D11 renderer initialized: {} (max texture {}px, pixel formats 0x{:x})",
		s.backendName, s.maxTextureSize, s.supportedPixelFormats);
	LogInfoLn("D3D11 present sync interval={} (VSync {})", s.presentSyncInterval,
		s.presentSyncInterval == 0 ? "off" : "on");
	return true;
}

void D3D11Backend::Shutdown()
{
	if (mImpl != nullptr)
		mImpl->ReleaseAll();
}

RenderTextureHandle D3D11Backend::CreateTexture(int theWidth, int theHeight, PixelFormat theFormat, bool theRepeat)
{
	Impl& s = *mImpl;
	if (!s.initialized || s.device == nullptr || theWidth <= 0 || theHeight <= 0)
		return 0;
	const DXGI_FORMAT aFormat = ToDXGIFormat(theFormat);
	if (aFormat == DXGI_FORMAT_UNKNOWN)
		return 0;

	D3D11_TEXTURE2D_DESC aDesc = {};
	aDesc.Width = (UINT)theWidth;
	aDesc.Height = (UINT)theHeight;
	aDesc.MipLevels = 1;
	aDesc.ArraySize = 1;
	aDesc.Format = aFormat;
	aDesc.SampleDesc.Count = 1;
	aDesc.Usage = D3D11_USAGE_DEFAULT;
	aDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

	ID3D11Texture2D* aTexture = nullptr;
	HRESULT aResult = s.device->CreateTexture2D(&aDesc, nullptr, &aTexture);
	if (FAILED(aResult) || aTexture == nullptr)
	{
		LogErrorLn("D3D11: failed to create a {}x{} texture (0x{:08x})", theWidth, theHeight, (unsigned)aResult);
		return 0;
	}

	ID3D11ShaderResourceView* aView = nullptr;
	aResult = s.device->CreateShaderResourceView(aTexture, nullptr, &aView);
	if (FAILED(aResult) || aView == nullptr)
	{
		LogErrorLn("D3D11: failed to create a texture view (0x{:08x})", (unsigned)aResult);
		aTexture->Release();
		return 0;
	}

	const RenderTextureHandle aHandle = s.nextTextureHandle++;
	Impl::TextureResource aResource;
	aResource.texture = aTexture;
	aResource.view = aView;
	aResource.format = theFormat;
	aResource.width = theWidth;
	aResource.height = theHeight;
	aResource.repeat = theRepeat;
	s.textures.emplace(aHandle, aResource);
	return aHandle;
}

void D3D11Backend::UploadTexture(RenderTextureHandle theTexture, int theWidth, int theHeight, const void* thePixels, PixelFormat theFormat)
{
	Impl& s = *mImpl;
	if (!s.initialized || s.context == nullptr || theTexture == 0 || thePixels == nullptr || theWidth <= 0 || theHeight <= 0)
		return;
	auto anItr = s.textures.find(theTexture);
	if (anItr == s.textures.end())
		return;

	const UINT aBytesPerPixel = BytesPerPixel(theFormat);
	if (aBytesPerPixel == 0)
		return;

	const void* aSource = thePixels;
	if (theFormat == PixelFormat_A4R4G4B4)
	{
		// The front end packs RGBA in bits 15..0. DXGI_FORMAT_B4G4R4A4_UNORM
		// names channels from least-significant to most-significant instead:
		// B in bits 3..0, G in 7..4, R in 11..8, A in 15..12.
		const size_t aCount = (size_t)theWidth * (size_t)theHeight;
		s.swizzleScratch.resize(aCount);
		const uint16_t* aInput = static_cast<const uint16_t*>(thePixels);
		uint16_t* aOutput = s.swizzleScratch.data();
		for (size_t i = 0; i < aCount; i++)
		{
			const uint16_t aValue = aInput[i];
			aOutput[i] = static_cast<uint16_t>((aValue >> 4) | ((aValue & 0x000Fu) << 12));
		}
		aSource = aOutput;
	}

	s.context->UpdateSubresource(anItr->second.texture, 0, nullptr, aSource,
		(UINT)theWidth * aBytesPerPixel, 0);
}

void D3D11Backend::DestroyTexture(RenderTextureHandle theTexture)
{
	Impl& s = *mImpl;
	if (theTexture == 0)
		return;
	auto anItr = s.textures.find(theTexture);
	if (anItr == s.textures.end())
		return;

	if (s.context != nullptr && s.currentView == anItr->second.view)
	{
		ID3D11ShaderResourceView* aNull = nullptr;
		s.context->PSSetShaderResources(0, 1, &aNull);
		s.currentView = nullptr;
	}

	SafeRelease(anItr->second.view);
	SafeRelease(anItr->second.texture);
	s.textures.erase(anItr);
}

bool D3D11Backend::ReadTexture(RenderTextureHandle theTexture, int theX, int theY, int theWidth, int theHeight, void* theRGBA)
{
	Impl& s = *mImpl;
	if (!s.initialized || s.device == nullptr || s.context == nullptr || theTexture == 0 || theRGBA == nullptr)
		return false;
	auto anItr = s.textures.find(theTexture);
	if (anItr == s.textures.end())
		return false;
	const Impl::TextureResource& aResource = anItr->second;
	if (theX < 0 || theY < 0 || theWidth <= 0 || theHeight <= 0
		|| theX + theWidth > aResource.width || theY + theHeight > aResource.height)
		return false;

	D3D11_TEXTURE2D_DESC aDesc = {};
	aResource.texture->GetDesc(&aDesc);
	D3D11_TEXTURE2D_DESC aStagingDesc = aDesc;
	aStagingDesc.Usage = D3D11_USAGE_STAGING;
	aStagingDesc.BindFlags = 0;
	aStagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	aStagingDesc.MiscFlags = 0;

	ID3D11Texture2D* aStaging = nullptr;
	HRESULT aResult = s.device->CreateTexture2D(&aStagingDesc, nullptr, &aStaging);
	if (FAILED(aResult) || aStaging == nullptr)
	{
		LogErrorLn("D3D11: failed to create a readback texture (0x{:08x})", (unsigned)aResult);
		return false;
	}

	s.context->CopyResource(aStaging, aResource.texture);

	D3D11_MAPPED_SUBRESOURCE aMapped = {};
	aResult = s.context->Map(aStaging, 0, D3D11_MAP_READ, 0, &aMapped);
	if (FAILED(aResult) || aMapped.pData == nullptr)
	{
		LogErrorLn("D3D11: failed to map a readback texture (0x{:08x})", (unsigned)aResult);
		aStaging->Release();
		return false;
	}

	const UINT aBytesPerPixel = BytesPerPixel(aResource.format);
	const uint8_t* aBase = static_cast<const uint8_t*>(aMapped.pData);
	uint8_t* aDestination = static_cast<uint8_t*>(theRGBA);

	for (int aRow = 0; aRow < theHeight; aRow++)
	{
		const uint8_t* aSource = aBase + (size_t)(theY + aRow) * aMapped.RowPitch + (size_t)theX * aBytesPerPixel;
		uint8_t* aOut = aDestination + (size_t)aRow * (size_t)theWidth * 4;
		if (aResource.format == PixelFormat_A4R4G4B4)
		{
			for (int aColumn = 0; aColumn < theWidth; aColumn++)
			{
				uint16_t aValue = 0;
				memcpy(&aValue, aSource + (size_t)aColumn * 2, 2);
				// DXGI_FORMAT_B4G4R4A4_UNORM: B bits 3..0, G 7..4, R 11..8, A 15..12.
				aOut[aColumn * 4 + 0] = (uint8_t)(((aValue >> 8) & 0x0Fu) * 17);
				aOut[aColumn * 4 + 1] = (uint8_t)(((aValue >> 4) & 0x0Fu) * 17);
				aOut[aColumn * 4 + 2] = (uint8_t)((aValue & 0x0Fu) * 17);
				aOut[aColumn * 4 + 3] = (uint8_t)(((aValue >> 12) & 0x0Fu) * 17);
			}
		}
		else if (aResource.format == PixelFormat_R5G6B5)
		{
			for (int aColumn = 0; aColumn < theWidth; aColumn++)
			{
				uint16_t aValue = 0;
				memcpy(&aValue, aSource + (size_t)aColumn * 2, 2);
				// DXGI_FORMAT_B5G6R5_UNORM: B bits 4..0, G 10..5, R 15..11.
				const uint8_t aR = (uint8_t)((aValue >> 11) & 0x1Fu);
				const uint8_t aG = (uint8_t)((aValue >> 5) & 0x3Fu);
				const uint8_t aB = (uint8_t)(aValue & 0x1Fu);
				aOut[aColumn * 4 + 0] = (uint8_t)((aR << 3) | (aR >> 2));
				aOut[aColumn * 4 + 1] = (uint8_t)((aG << 2) | (aG >> 4));
				aOut[aColumn * 4 + 2] = (uint8_t)((aB << 3) | (aB >> 2));
				aOut[aColumn * 4 + 3] = 0xFF;
			}
		}
		else
		{
			memcpy(aOut, aSource, (size_t)theWidth * 4);
		}
	}

	s.context->Unmap(aStaging, 0);
	aStaging->Release();
	return true;
}

void D3D11Backend::SetViewport(int theX, int theY, int theWidth, int theHeight)
{
	Impl& s = *mImpl;
	if (!s.initialized || s.context == nullptr)
		return;
	if (!s.EnsureSwapchainSize())
		return;
	if (theWidth <= 0 || theHeight <= 0)
		return;

	const int aLeft = std::max(0, theX);
	const int aTop = std::max(0, theY);
	const int aRight = std::min(s.swapchainWidth, theX + theWidth);
	const int aBottom = std::min(s.swapchainHeight, theY + theHeight);
	if (aRight <= aLeft || aBottom <= aTop)
		return;

	D3D11_VIEWPORT aViewport = {};
	aViewport.TopLeftX = (float)aLeft;
	aViewport.TopLeftY = (float)aTop;
	aViewport.Width = (float)(aRight - aLeft);
	aViewport.Height = (float)(aBottom - aTop);
	aViewport.MinDepth = 0.0f;
	aViewport.MaxDepth = 1.0f;
	s.context->RSSetViewports(1, &aViewport);

	D3D11_RECT aScissor = { aLeft, aTop, aRight, aBottom };
	s.context->RSSetScissorRects(1, &aScissor);
}

void D3D11Backend::Submit(const RenderVertex* theVertices, uint32_t theVertexCount,
	const RenderDrawCommand* theCommands, uint32_t theCommandCount)
{
	Impl& s = *mImpl;
	if (!s.initialized || s.context == nullptr || theVertices == nullptr || theCommands == nullptr
		|| theVertexCount == 0 || theCommandCount == 0)
		return;

	s.EnsureSwapchainSize();
	if (!s.EnsureVertexCapacity(theVertexCount))
		return;

	D3D11_MAPPED_SUBRESOURCE aVertexMap = {};
	HRESULT aResult = s.context->Map(s.vertexBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &aVertexMap);
	if (FAILED(aResult) || aVertexMap.pData == nullptr)
		return;
	memcpy(aVertexMap.pData, theVertices, (size_t)theVertexCount * sizeof(RenderVertex));
	s.context->Unmap(s.vertexBuffer, 0);

	UINT aStride = (UINT)sizeof(RenderVertex);
	UINT aOffset = 0;
	ID3D11Buffer* aVertexBuffer = s.vertexBuffer;
	s.context->IASetVertexBuffers(0, 1, &aVertexBuffer, &aStride, &aOffset);
	s.context->IASetInputLayout(s.inputLayout);
	s.context->VSSetShader(s.vertexShader, nullptr, 0);
	s.context->PSSetShader(s.pixelShader, nullptr, 0);
	s.context->VSSetConstantBuffers(0, 1, &s.constantBuffer);
	s.context->PSSetConstantBuffers(0, 1, &s.constantBuffer);

	for (uint32_t i = 0; i < theCommandCount; i++)
	{
		const RenderDrawCommand& aCommand = theCommands[i];
		if (aCommand.vertexCount == 0)
			continue;

		D3D11_PRIMITIVE_TOPOLOGY aTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
		switch (aCommand.primitive)
		{
		case RenderPrimitiveType::Triangles: aTopology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST; break;
		case RenderPrimitiveType::TriangleStrip: aTopology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP; break;
		case RenderPrimitiveType::LineStrip: aTopology = D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP; break;
		case RenderPrimitiveType::TriangleFan:
		default:
			continue; // Triangle fans are expanded by RenderInterface::GfxEnd().
		}
		if (s.currentTopology != (int)aTopology)
		{
			s.context->IASetPrimitiveTopology(aTopology);
			s.currentTopology = (int)aTopology;
		}

		const int aBlendIndex = aCommand.state.mixedBlend ? 2
			: (aCommand.state.blend == RenderBlendMode::Additive ? 1 : 0);
		if (s.currentBlend != aBlendIndex)
		{
			s.context->OMSetBlendState(s.blendStates[aBlendIndex], nullptr, 0xFFFFFFFF);
			s.currentBlend = aBlendIndex;
		}

		D3D11_MAPPED_SUBRESOURCE aConstantsMap = {};
		if (FAILED(s.context->Map(s.constantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &aConstantsMap))
			|| aConstantsMap.pData == nullptr)
			continue;
		D3D11DrawConstants* aConstants = static_cast<D3D11DrawConstants*>(aConstantsMap.pData);
		memcpy(aConstants->viewProj, s.ortho, sizeof(s.ortho));
		memcpy(aConstants->uvBounds, aCommand.state.uvBounds, sizeof(aConstants->uvBounds));
		aConstants->useTexture = aCommand.state.useTexture ? 1 : 0;
		aConstants->clampUvEnabled = aCommand.state.clampUv ? 1 : 0;
		aConstants->mixedBlend = aCommand.state.mixedBlend ? 1 : 0;
		aConstants->padding = 0;
		s.context->Unmap(s.constantBuffer, 0);

		ID3D11ShaderResourceView* aView = s.whiteView;
		bool aRepeat = false;
		if (aCommand.state.useTexture)
		{
			auto anItr = s.textures.find(aCommand.state.texture);
			if (anItr != s.textures.end())
			{
				aView = anItr->second.view;
				aRepeat = anItr->second.repeat;
			}
		}
		if (s.currentView != aView)
		{
			s.context->PSSetShaderResources(0, 1, &aView);
			s.currentView = aView;
		}

		const int aLinear = aCommand.state.linearFilter ? 1 : 0;
		const int aRepeatIndex = aRepeat ? 1 : 0;
		const int aSamplerIndex = aLinear * 2 + aRepeatIndex;
		if (s.currentSampler != aSamplerIndex)
		{
			s.context->PSSetSamplers(0, 1, &s.samplerStates[aLinear][aRepeatIndex]);
			s.currentSampler = aSamplerIndex;
		}

		s.context->Draw(aCommand.vertexCount, aCommand.firstVertex);
	}
}

void D3D11Backend::Present()
{
	Impl& s = *mImpl;
	if (!s.initialized || s.swapChain == nullptr || s.context == nullptr)
		return;

	s.EnsureSwapchainSize();

	const HRESULT aResult = s.swapChain->Present(s.presentSyncInterval, 0);
	if (FAILED(aResult))
	{
		LogErrorLn("D3D11: swapchain Present failed (0x{:08x})", (unsigned)aResult);
		return;
	}

	// The DISCARD swap effect leaves the back buffer contents undefined after
	// Present. Clear it here so the next frame starts with the same black bars
	// as the OpenGL backend's post-swap clear.
	if (s.renderTargetView != nullptr)
	{
		const float aClearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		s.context->ClearRenderTargetView(s.renderTargetView, aClearColor);
	}
}
