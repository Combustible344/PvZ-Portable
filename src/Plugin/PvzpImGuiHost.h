#pragma once
#include <string_view>

namespace Sexy
{
	class Graphics;
}

namespace PvzpImGuiHost
{
	void Initialize();
	void Shutdown();
	bool IsInitialized();

	// One ImGui frame per game frame; the script manager window is built between them.
	void NewFrame();
	void Render();

	// Called by SexyAppBase::DrawDirtyStuff() after the game widgets were drawn.
	void RenderOverlay(Sexy::Graphics& theGraphics);

	// Input is forwarded by the platform event loop before WidgetManager sees it.
	bool IsCapturingMouse();
	void OnMouseMove(float theX, float theY);
	void OnMouseButton(int theButton, bool theDown);
	void OnMouseWheel(float theDelta);
	void OnMouseLeave();

	// Keyboard forwarding for ImGui text inputs in on_imgui() plugin tabs.
	bool IsCapturingText();
	bool OnKeyDown(int theKey, unsigned int theModifiers);
	bool OnKeyUp(int theKey, unsigned int theModifiers);
	bool OnTextInput(std::string_view theText);
}
