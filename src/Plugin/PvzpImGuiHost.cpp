#include "Plugin/PvzpImGuiHost.h"

#include "SexyAppFramework/SexyAppBase.h"
#include "SexyAppFramework/graphics/Graphics.h"
#include "SexyAppFramework/graphics/MemoryImage.h"
#include "SexyAppFramework/graphics/TriVertex.h"
#include "SexyAppFramework/widget/WidgetManager.h"
#include "FileSystem.h"
#include "PvzpLib/PvzpLog.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace
{
	bool gInitialized = false;
	bool gFrameActive = false;
	std::unique_ptr<Sexy::MemoryImage> gFontAtlasTexture;
	uint64_t gLastFrameMs = 0;
	std::ofstream gTraceFile;
	bool gTraceDragging = false;
	uint64_t gTraceUntilMs = 0;
	uint64_t gTraceFrameIndex = 0;

	uint64_t NowMs();

	void OpenTraceFile()
	{
		const std::string aPath = Sexy::GetAppDataPath("imgui_drag_trace.log");
		gTraceFile.open(Sexy::PathFromU8(aPath), std::ios::binary | std::ios::trunc);
		if (!gTraceFile)
		{
			PvzpLogLn("[imgui-trace] could not open {}", aPath);
			return;
		}
		std::string aBackend = "auto";
		if (const char* aValue = std::getenv("PVZP_RENDER_BACKEND"); aValue != nullptr)
			aBackend = aValue;
		const char* aVsync = std::getenv("PVZP_D3D11_VSYNC");
		gTraceFile << "# imgui drag trace, steady-clock ms; backend env=" << aBackend
			<< " d3d11_vsync=" << (aVsync != nullptr ? aVsync : "default(1)") << '\n';
		gTraceFile << "# t event/pre/post/render; input coordinates are ImGui logical pixels\n";
		gTraceFile << "# start t=" << NowMs() << '\n';
		gTraceFile.flush();
		PvzpLogLn("[imgui-trace] writing {}", aPath);
	}

	void TraceLine(std::string_view theLine)
	{
		if (gTraceFile)
			gTraceFile << theLine << '\n';
	}

	bool TraceActive()
	{
		return gTraceDragging || (gTraceUntilMs != 0 && NowMs() <= gTraceUntilMs);
	}

	uint64_t NowMs()
	{
		using namespace std::chrono;
		return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
	}

	ImVec2 GetDisplaySize()
	{
		const Sexy::SexyAppBase* aApp = Sexy::gSexyAppBase;
		if (aApp != nullptr && aApp->mWidgetManager != nullptr)
		{
			const Sexy::Rect& aRect = aApp->mWidgetManager->mMouseDestRect;
			if (aRect.mWidth > 0 && aRect.mHeight > 0)
				return ImVec2(static_cast<float>(aRect.mWidth), static_cast<float>(aRect.mHeight));
		}
		return ImVec2(800.0f, 600.0f);
	}

	bool CreateFontTexture()
	{
		ImGuiIO& io = ImGui::GetIO();
		unsigned char* aPixels = nullptr;
		int aWidth = 0;
		int aHeight = 0;
		io.Fonts->GetTexDataAsRGBA32(&aPixels, &aWidth, &aHeight);
		if (aPixels == nullptr || aWidth <= 0 || aHeight <= 0)
			return false;

		std::vector<uint32_t> aBits(static_cast<size_t>(aWidth) * static_cast<size_t>(aHeight));
		for (size_t i = 0; i < aBits.size(); ++i)
		{
			const unsigned char* aPixel = aPixels + i * 4;
			// MemoryImage::SetBits expects 0xAARRGGBB; GetTexDataAsRGBA32 gives R,G,B,A bytes.
			aBits[i] = (static_cast<uint32_t>(aPixel[3]) << 24)
				| (static_cast<uint32_t>(aPixel[0]) << 16)
				| (static_cast<uint32_t>(aPixel[1]) << 8)
				| static_cast<uint32_t>(aPixel[2]);
		}

		auto aTexture = std::make_unique<Sexy::MemoryImage>(Sexy::gSexyAppBase);
		aTexture->SetImageMode(true, true);
		aTexture->SetBits(aBits.data(), aWidth, aHeight, true);
		gFontAtlasTexture = std::move(aTexture);
		io.Fonts->SetTexID(reinterpret_cast<ImTextureID>(gFontAtlasTexture.get()));
		io.Fonts->ClearTexData();
		return true;
	}

	struct ClipVertex
	{
		float x, y, u, v;
		uint32_t color;
	};

	uint32_t ImGuiColorToArgb(ImU32 theColor)
	{
		// ImGui packs 0xAABBGGRR; Sexy TriVertex uses 0xAARRGGBB.
		uint32_t aColor = (theColor & 0xFF000000u)
			| ((theColor & 0x000000FFu) << 16)
			| (theColor & 0x0000FF00u)
			| ((theColor & 0x00FF0000u) >> 16);
		// A zero TriVertex color means "use the draw call color"; use a
		// transparent non-zero value so fully transparent ImGui vertices stay invisible.
		return aColor != 0 ? aColor : 1u;
	}

	ClipVertex MakeClipVertex(const ImDrawVert& theVertex)
	{
		return ClipVertex{ theVertex.pos.x, theVertex.pos.y, theVertex.uv.x, theVertex.uv.y, ImGuiColorToArgb(theVertex.col) };
	}

	bool Inside(const ClipVertex& theVertex, int theEdge, float theBound)
	{
		switch (theEdge)
		{
		case 0: return theVertex.x >= theBound;
		case 1: return theVertex.x <= theBound;
		case 2: return theVertex.y >= theBound;
		default: return theVertex.y <= theBound;
		}
	}

	ClipVertex Intersect(const ClipVertex& theA, const ClipVertex& theB, int theEdge, float theBound)
	{
		float aT = 0.0f;
		if (theEdge <= 1)
		{
			const float aDelta = theB.x - theA.x;
			if (aDelta != 0.0f)
				aT = (theBound - theA.x) / aDelta;
		}
		else
		{
			const float aDelta = theB.y - theA.y;
			if (aDelta != 0.0f)
				aT = (theBound - theA.y) / aDelta;
		}
		aT = std::clamp(aT, 0.0f, 1.0f);
		ClipVertex aResult;
		aResult.x = theA.x + (theB.x - theA.x) * aT;
		aResult.y = theA.y + (theB.y - theA.y) * aT;
		aResult.u = theA.u + (theB.u - theA.u) * aT;
		aResult.v = theA.v + (theB.v - theA.v) * aT;
		const float aA = static_cast<float>((theA.color >> 24) & 0xFF);
		const float aR = static_cast<float>((theA.color >> 16) & 0xFF);
		const float aG = static_cast<float>((theA.color >> 8) & 0xFF);
		const float aB = static_cast<float>(theA.color & 0xFF);
		const float bA = static_cast<float>((theB.color >> 24) & 0xFF);
		const float bR = static_cast<float>((theB.color >> 16) & 0xFF);
		const float bG = static_cast<float>((theB.color >> 8) & 0xFF);
		const float bB = static_cast<float>(theB.color & 0xFF);
		aResult.color = (static_cast<uint32_t>(aA + (bA - aA) * aT) << 24)
			| (static_cast<uint32_t>(aR + (bR - aR) * aT) << 16)
			| (static_cast<uint32_t>(aG + (bG - aG) * aT) << 8)
			| static_cast<uint32_t>(aB + (bB - aB) * aT);
		return aResult;
	}

	// The game's triangle texture path has no per-call scissor argument, so clip
	// the (already small) ImGui triangles against the command's clip rectangle.
	void ClipAndAppendTriangle(const ImDrawVert& theA, const ImDrawVert& theB, const ImDrawVert& theC,
		const float theMinX, const float theMinY, const float theMaxX, const float theMaxY,
		std::vector<std::array<Sexy::TriVertex, 3>>& theOut)
	{
		ClipVertex aBufferA[16];
		ClipVertex aBufferB[16];
		aBufferA[0] = MakeClipVertex(theA);
		aBufferA[1] = MakeClipVertex(theB);
		aBufferA[2] = MakeClipVertex(theC);
		ClipVertex* aSource = aBufferA;
		ClipVertex* aDestination = aBufferB;
		int aCount = 3;

		const float aBounds[4] = { theMinX, theMaxX, theMinY, theMaxY };
		for (int aEdge = 0; aEdge < 4 && aCount > 0; ++aEdge)
		{
			int anOutCount = 0;
			for (int i = 0; i < aCount; ++i)
			{
				const ClipVertex& aCurrent = aSource[i];
				const ClipVertex& aPrevious = aSource[(i + aCount - 1) % aCount];
				const bool aCurrentInside = Inside(aCurrent, aEdge, aBounds[aEdge]);
				const bool aPreviousInside = Inside(aPrevious, aEdge, aBounds[aEdge]);
				if (aCurrentInside)
				{
					if (!aPreviousInside)
						aDestination[anOutCount++] = Intersect(aPrevious, aCurrent, aEdge, aBounds[aEdge]);
					aDestination[anOutCount++] = aCurrent;
				}
				else if (aPreviousInside)
				{
					aDestination[anOutCount++] = Intersect(aPrevious, aCurrent, aEdge, aBounds[aEdge]);
				}
			}
			std::swap(aSource, aDestination);
			aCount = anOutCount;
		}

		for (int i = 1; i + 1 < aCount; ++i)
		{
			const ClipVertex* aTriangle[3] = { &aSource[0], &aSource[i], &aSource[i + 1] };
			std::array<Sexy::TriVertex, 3> aOutput;
			for (int aVertex = 0; aVertex < 3; ++aVertex)
			{
				aOutput[aVertex].x = aTriangle[aVertex]->x;
				aOutput[aVertex].y = aTriangle[aVertex]->y;
				aOutput[aVertex].u = aTriangle[aVertex]->u;
				aOutput[aVertex].v = aTriangle[aVertex]->v;
				aOutput[aVertex].color = aTriangle[aVertex]->color;
			}
			theOut.push_back(aOutput);
		}
	}

	void RenderDrawList(ImDrawList* theList, Sexy::Graphics& theGraphics)
	{
		theGraphics.SetColorizeImages(false);
		theGraphics.SetColor(Sexy::Color::White);
		theGraphics.SetDrawMode(Sexy::Graphics::DRAWMODE_NORMAL);
		theGraphics.SetLinearBlend(true);
		std::vector<std::array<Sexy::TriVertex, 3>> aTriangles;

		for (int aCommandIndex = 0; aCommandIndex < theList->CmdBuffer.Size; ++aCommandIndex)
		{
			const ImDrawCmd& aCommand = theList->CmdBuffer[aCommandIndex];
			if (aCommand.UserCallback != nullptr || aCommand.ElemCount == 0)
				continue;

			const uintptr_t aTextureValue = static_cast<uintptr_t>(aCommand.GetTexID());
			Sexy::MemoryImage* aTexture = reinterpret_cast<Sexy::MemoryImage*>(aTextureValue);
			if (aTextureValue == 0 || aTexture != gFontAtlasTexture.get())
				continue;

			const float aMinX = aCommand.ClipRect.x;
			const float aMinY = aCommand.ClipRect.y;
			const float aMaxX = aCommand.ClipRect.z;
			const float aMaxY = aCommand.ClipRect.w;
			if (aMaxX <= aMinX || aMaxY <= aMinY)
				continue;

			aTriangles.clear();
			const size_t aWantedCapacity = aCommand.ElemCount / 3;
			if (aTriangles.capacity() < aWantedCapacity)
				aTriangles.reserve(aWantedCapacity);

			for (unsigned int aElement = 0; aElement + 2 < aCommand.ElemCount; aElement += 3)
			{
				const ImDrawIdx aIndex0 = theList->IdxBuffer[aCommand.IdxOffset + aElement];
				const ImDrawIdx aIndex1 = theList->IdxBuffer[aCommand.IdxOffset + aElement + 1];
				const ImDrawIdx aIndex2 = theList->IdxBuffer[aCommand.IdxOffset + aElement + 2];
				const ImDrawVert& aVertex0 = theList->VtxBuffer[aCommand.VtxOffset + aIndex0];
				const ImDrawVert& aVertex1 = theList->VtxBuffer[aCommand.VtxOffset + aIndex1];
				const ImDrawVert& aVertex2 = theList->VtxBuffer[aCommand.VtxOffset + aIndex2];
				ClipAndAppendTriangle(aVertex0, aVertex1, aVertex2, aMinX, aMinY, aMaxX, aMaxY, aTriangles);
			}

			if (!aTriangles.empty())
				theGraphics.DrawTrianglesTex(aTexture, reinterpret_cast<Sexy::TriVertex(*)[3]>(aTriangles.data()),
					static_cast<int>(aTriangles.size()));
		}
	}
}

namespace PvzpImGuiHost
{
	void Initialize()
	{
		if (gInitialized)
			return;

		IMGUI_CHECKVERSION();
		ImGui::CreateContext();
		OpenTraceFile();
		ImGuiIO& io = ImGui::GetIO();
		// The OS can queue several mouse-move messages between two game frames.
		// Process the latest mouse state in the current frame instead of
		// trickling stale drag positions into later frames.
		io.ConfigInputTrickleEventQueue = false;
		io.IniFilename = nullptr;
		io.LogFilename = nullptr;
		io.BackendPlatformName = "PvZ-Portable";
		io.BackendRendererName = "PvZ-Portable Graphics";
		ImGui::StyleColorsDark();
		io.Fonts->AddFontDefault();

		if (!CreateFontTexture())
		{
			ImGui::DestroyContext();
			return;
		}

		gInitialized = true;
		gFrameActive = false;
		gLastFrameMs = 0;
	}

	void Shutdown()
	{
		if (!gInitialized)
			return;
		if (gTraceFile)
		{
			gTraceFile.flush();
			gTraceFile.close();
		}
		ImGui::DestroyContext();
		gInitialized = false;
		gFrameActive = false;
		gFontAtlasTexture.reset();
	}

	bool IsInitialized()
	{
		return gInitialized;
	}

	void NewFrame()
	{
		if (!gInitialized || gFrameActive)
			return;

		const uint64_t aNow = NowMs();
		ImGuiIO& io = ImGui::GetIO();
		const bool aTrace = TraceActive();
		if (aTrace)
		{
			const ImGuiContext& aContext = *ImGui::GetCurrentContext();
			TraceLine(std::format("pre  t={} n={} queue={} mousePrev=({:.2f},{:.2f}) mouseDown={} capture={}",
				aNow, gTraceFrameIndex, aContext.InputEventsQueue.Size,
				io.MousePos.x, io.MousePos.y, io.MouseDown[0], io.WantCaptureMouse));
		}
		io.DisplaySize = GetDisplaySize();
		io.DeltaTime = gLastFrameMs == 0 ? 1.0f / 60.0f : std::clamp(static_cast<float>(aNow - gLastFrameMs) / 1000.0f, 0.001f, 0.25f);
		gLastFrameMs = aNow;
		ImGui::NewFrame();
		gFrameActive = true;
		if (aTrace)
		{
			const ImGuiContext& aContext = *ImGui::GetCurrentContext();
			if (aContext.MovingWindow != nullptr)
			{
				const ImVec2 aWindowPos = aContext.MovingWindow->Pos;
				const ImVec2 aResidual(aWindowPos.x + aContext.ActiveIdClickOffset.x - io.MousePos.x,
					aWindowPos.y + aContext.ActiveIdClickOffset.y - io.MousePos.y);
				TraceLine(std::format("post t={} n={} mouse=({:.2f},{:.2f}) prev=({:.2f},{:.2f}) delta=({:.2f},{:.2f}) dt={:.2f}ms moving=1 win=({:.2f},{:.2f}) clickOffset=({:.2f},{:.2f}) residual=({:.2f},{:.2f})",
					aNow, gTraceFrameIndex, io.MousePos.x, io.MousePos.y, io.MousePosPrev.x, io.MousePosPrev.y,
					io.MouseDelta.x, io.MouseDelta.y, io.DeltaTime * 1000.0f, aWindowPos.x, aWindowPos.y,
					aContext.ActiveIdClickOffset.x, aContext.ActiveIdClickOffset.y, aResidual.x, aResidual.y));
			}
			else
			{
				TraceLine(std::format("post t={} n={} mouse=({:.2f},{:.2f}) prev=({:.2f},{:.2f}) delta=({:.2f},{:.2f}) dt={:.2f}ms moving=0",
					aNow, gTraceFrameIndex, io.MousePos.x, io.MousePos.y, io.MousePosPrev.x, io.MousePosPrev.y,
					io.MouseDelta.x, io.MouseDelta.y, io.DeltaTime * 1000.0f));
			}
			++gTraceFrameIndex;
		}
	}

	void Render()
	{
		if (!gInitialized || !gFrameActive)
			return;
		ImGui::Render();
		gFrameActive = false;
		if (TraceActive())
		{
			const ImGuiContext& aContext = *ImGui::GetCurrentContext();
			if (aContext.MovingWindow != nullptr)
				TraceLine(std::format("rend t={} win=({:.2f},{:.2f}) mouse=({:.2f},{:.2f})",
					NowMs(), aContext.MovingWindow->Pos.x, aContext.MovingWindow->Pos.y,
					ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y));
			gTraceFile.flush();
		}
	}

	void RenderOverlay(Sexy::Graphics& theGraphics)
	{
		if (!gInitialized)
			return;
		ImDrawData* aData = ImGui::GetDrawData();
		if (aData == nullptr || !aData->Valid)
			return;

		for (int aListIndex = 0; aListIndex < aData->CmdListsCount; ++aListIndex)
		{
			ImDrawList* aList = aData->CmdLists[aListIndex];
			if (aList != nullptr)
				RenderDrawList(aList, theGraphics);
		}
	}

	bool IsCapturingMouse()
	{
		return gInitialized && ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureMouse;
	}

	void OnMouseMove(float theX, float theY)
	{
		if (gInitialized)
		{
			ImGui::GetIO().AddMousePosEvent(theX, theY);
			if (TraceActive())
				TraceLine(std::format("evt  t={} move=({:.1f},{:.1f}) queue={} capture={}",
					NowMs(), theX, theY, ImGui::GetCurrentContext()->InputEventsQueue.Size, ImGui::GetIO().WantCaptureMouse));
		}
	}

	void OnMouseButton(int theButton, bool theDown)
	{
		if (gInitialized)
		{
			ImGuiIO& io = ImGui::GetIO();
			if (theButton == 0)
			{
				if (theDown)
					gTraceDragging = true;
				else if (!theDown && gTraceDragging)
				{
					gTraceDragging = false;
					gTraceUntilMs = NowMs() + 300;
				}
			}
			ImGui::GetIO().AddMouseButtonEvent(theButton, theDown);
			if (TraceActive())
				TraceLine(std::format("evt  t={} button={} down={} queue={} capture={}",
					NowMs(), theButton, theDown, ImGui::GetCurrentContext()->InputEventsQueue.Size, io.WantCaptureMouse));
		}
	}

	void OnMouseWheel(float theDelta)
	{
		if (gInitialized)
		{
			ImGui::GetIO().AddMouseWheelEvent(0.0f, theDelta / 120.0f);
			if (TraceActive())
				TraceLine(std::format("evt  t={} wheel={}", NowMs(), theDelta));
		}
	}

	void OnMouseLeave()
	{
		if (gInitialized)
		{
			ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
			if (TraceActive())
				TraceLine(std::format("evt  t={} mouseLeave", NowMs()));
		}
	}
}
