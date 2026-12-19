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

#include "platform/win32/Win32Platform.h"

#include <algorithm>
#include <deque>
#include <filesystem>
#include <iterator>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#ifndef UNICODE
#define UNICODE
#endif

#include <windows.h>
#include <windowsx.h>
#include <timeapi.h>
#include <imm.h>
#include <shlobj.h>
#include <GL/gl.h>
#ifdef PVZP_HAVE_VULKAN
#include <vulkan/vulkan.h>
#endif

#undef CreateWindow

#include "misc/Log.h"
#include "Plugin/PvzpImGuiHost.h"
#include "platform/Platform.h"
#include "sound/SoftwareAudio.h"

using namespace Sexy;

namespace
{

constexpr wchar_t kWindowClassName[] = L"PvZPortableNativeWindow";
constexpr uint32_t kDefaultWindowStyle = WS_OVERLAPPEDWINDOW;
constexpr uint32_t kNonResizableWindowStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

std::string WideToUtf8(std::wstring_view theText)
{
	if (theText.empty())
		return {};

	const int aBytes = WideCharToMultiByte(CP_UTF8, 0, theText.data(), static_cast<int>(theText.size()), nullptr, 0, nullptr, nullptr);
	if (aBytes <= 0)
		return {};
	std::string aResult(static_cast<size_t>(aBytes), '\0');
	WideCharToMultiByte(CP_UTF8, 0, theText.data(), static_cast<int>(theText.size()), aResult.data(), aBytes, nullptr, nullptr);
	return aResult;
}

std::wstring Utf8ToWide(std::string_view theText)
{
	if (theText.empty())
		return {};

	const int aChars = MultiByteToWideChar(CP_UTF8, 0, theText.data(), static_cast<int>(theText.size()), nullptr, 0);
	if (aChars <= 0)
		return {};
	std::wstring aResult(static_cast<size_t>(aChars), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, theText.data(), static_cast<int>(theText.size()), aResult.data(), aChars);
	return aResult;
}

std::wstring GetModuleFileNameString()
{
	std::wstring aBuffer(MAX_PATH, L'\0');
	for (;;)
	{
		const DWORD aLength = GetModuleFileNameW(nullptr, aBuffer.data(), static_cast<DWORD>(aBuffer.size()));
		if (aLength == 0)
			return {};
		if (aLength < aBuffer.size() - 1)
		{
			aBuffer.resize(aLength);
			return aBuffer;
		}
		aBuffer.resize(aBuffer.size() * 2);
	}
}

KeyCode VirtualKeyToKeyCode(WPARAM theKey)
{
	switch (theKey)
	{
		case VK_SHIFT:
		case VK_LSHIFT:
		case VK_RSHIFT:
			return KEYCODE_SHIFT;
		case VK_CONTROL:
		case VK_LCONTROL:
		case VK_RCONTROL:
			return KEYCODE_CONTROL;
		case VK_MENU:
		case VK_LMENU:
		case VK_RMENU:
			return KEYCODE_MENU;
		case VK_CANCEL: return KEYCODE_CANCEL;
		case VK_BACK: return KEYCODE_BACK;
		case VK_TAB: return KEYCODE_TAB;
		case VK_CLEAR: return KEYCODE_CLEAR;
		case VK_RETURN: return KEYCODE_RETURN;
		case VK_PAUSE: return KEYCODE_PAUSE;
		case VK_CAPITAL: return KEYCODE_CAPITAL;
		case VK_ESCAPE: return KEYCODE_ESCAPE;
		case VK_SPACE: return KEYCODE_SPACE;
		case VK_PRIOR: return KEYCODE_PRIOR;
		case VK_NEXT: return KEYCODE_NEXT;
		case VK_END: return KEYCODE_END;
		case VK_HOME: return KEYCODE_HOME;
		case VK_LEFT: return KEYCODE_LEFT;
		case VK_UP: return KEYCODE_UP;
		case VK_RIGHT: return KEYCODE_RIGHT;
		case VK_DOWN: return KEYCODE_DOWN;
		case VK_SELECT: return KEYCODE_SELECT;
		case VK_PRINT: return KEYCODE_PRINT;
		case VK_EXECUTE: return KEYCODE_EXECUTE;
		case VK_SNAPSHOT: return KEYCODE_SNAPSHOT;
		case VK_INSERT: return KEYCODE_INSERT;
		case VK_DELETE: return KEYCODE_DELETE;
		case VK_HELP: return KEYCODE_HELP;
		case VK_LWIN: return KEYCODE_LWIN;
		case VK_RWIN: return KEYCODE_RWIN;
		case VK_APPS: return KEYCODE_APPS;
		case VK_NUMPAD0: return KEYCODE_NUMPAD0;
		case VK_NUMPAD1: return KEYCODE_NUMPAD1;
		case VK_NUMPAD2: return KEYCODE_NUMPAD2;
		case VK_NUMPAD3: return KEYCODE_NUMPAD3;
		case VK_NUMPAD4: return KEYCODE_NUMPAD4;
		case VK_NUMPAD5: return KEYCODE_NUMPAD5;
		case VK_NUMPAD6: return KEYCODE_NUMPAD6;
		case VK_NUMPAD7: return KEYCODE_NUMPAD7;
		case VK_NUMPAD8: return KEYCODE_NUMPAD8;
		case VK_NUMPAD9: return KEYCODE_NUMPAD9;
		case VK_MULTIPLY: return KEYCODE_MULTIPLY;
		case VK_ADD: return KEYCODE_ADD;
		case VK_SEPARATOR: return KEYCODE_SEPARATOR;
		case VK_SUBTRACT: return KEYCODE_SUBTRACT;
		case VK_DECIMAL: return KEYCODE_DECIMAL;
		case VK_DIVIDE: return KEYCODE_DIVIDE;
		case VK_F1: return KEYCODE_F1;
		case VK_F2: return KEYCODE_F2;
		case VK_F3: return KEYCODE_F3;
		case VK_F4: return KEYCODE_F4;
		case VK_F5: return KEYCODE_F5;
		case VK_F6: return KEYCODE_F6;
		case VK_F7: return KEYCODE_F7;
		case VK_F8: return KEYCODE_F8;
		case VK_F9: return KEYCODE_F9;
		case VK_F10: return KEYCODE_F10;
		case VK_F11: return KEYCODE_F11;
		case VK_F12: return KEYCODE_F12;
		case VK_F13: return KEYCODE_F13;
		case VK_F14: return KEYCODE_F14;
		case VK_F15: return KEYCODE_F15;
		case VK_F16: return KEYCODE_F16;
		case VK_F17: return KEYCODE_F17;
		case VK_F18: return KEYCODE_F18;
		case VK_F19: return KEYCODE_F19;
		case VK_F20: return KEYCODE_F20;
		case VK_F21: return KEYCODE_F21;
		case VK_F22: return KEYCODE_F22;
		case VK_F23: return KEYCODE_F23;
		case VK_F24: return KEYCODE_F24;
		case VK_NUMLOCK: return KEYCODE_NUMLOCK;
		case VK_SCROLL: return KEYCODE_SCROLL;
		default:
			if ((theKey >= 'A' && theKey <= 'Z') || (theKey >= '0' && theKey <= '9'))
				return static_cast<KeyCode>(theKey);
			return KEYCODE_UNKNOWN;
	}
}

uint32_t CurrentKeyModifiers()
{
	uint32_t aResult = 0;
	if (GetKeyState(VK_SHIFT) & 0x8000)
		aResult |= PLATFORM_KEYMOD_SHIFT;
	if (GetKeyState(VK_CONTROL) & 0x8000)
		aResult |= PLATFORM_KEYMOD_CTRL;
	if (GetKeyState(VK_MENU) & 0x8000)
		aResult |= PLATFORM_KEYMOD_ALT;
	if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000)
		aResult |= PLATFORM_KEYMOD_GUI;
	return aResult;
}

struct CursorHandle
{
	HCURSOR handle = nullptr;
	bool destroy = false;
};

void AppendUtf8CodePoint(std::string& theText, uint32_t theCodePoint)
{
	if (theCodePoint <= 0x7F)
	{
		theText.push_back(static_cast<char>(theCodePoint));
	}
	else if (theCodePoint <= 0x7FF)
	{
		theText.push_back(static_cast<char>(0xC0 | (theCodePoint >> 6)));
		theText.push_back(static_cast<char>(0x80 | (theCodePoint & 0x3F)));
	}
	else if (theCodePoint <= 0xFFFF)
	{
		theText.push_back(static_cast<char>(0xE0 | (theCodePoint >> 12)));
		theText.push_back(static_cast<char>(0x80 | ((theCodePoint >> 6) & 0x3F)));
		theText.push_back(static_cast<char>(0x80 | (theCodePoint & 0x3F)));
	}
	else
	{
		theText.push_back(static_cast<char>(0xF0 | (theCodePoint >> 18)));
		theText.push_back(static_cast<char>(0x80 | ((theCodePoint >> 12) & 0x3F)));
		theText.push_back(static_cast<char>(0x80 | ((theCodePoint >> 6) & 0x3F)));
		theText.push_back(static_cast<char>(0x80 | (theCodePoint & 0x3F)));
	}
}

void AppendUtf16CodeUnit(std::string& theText, wchar_t theChar, wchar_t& thePendingHighSurrogate)
{
	const uint32_t aChar = static_cast<uint32_t>(theChar);
	if (aChar >= 0xD800 && aChar <= 0xDBFF)
	{
		thePendingHighSurrogate = theChar;
		return;
	}

	if (aChar >= 0xDC00 && aChar <= 0xDFFF && thePendingHighSurrogate != 0)
	{
		const uint32_t aCodePoint = 0x10000 + ((static_cast<uint32_t>(thePendingHighSurrogate) - 0xD800) << 10) + (aChar - 0xDC00);
		thePendingHighSurrogate = 0;
		AppendUtf8CodePoint(theText, aCodePoint);
		return;
	}

	thePendingHighSurrogate = 0;
	AppendUtf8CodePoint(theText, aChar);
}

} // namespace

namespace Sexy
{

struct Win32PlatformBackend::Impl
{
	HINSTANCE instance = nullptr;
	HWND hwnd = nullptr;
	WNDPROC oldWindowProc = nullptr; // unused; kept for ABI friendly padding
	bool windowedStyleSaved = false;
	LONG_PTR windowedStyle = 0;
	RECT windowedRect{};
	int width = 0;
	int height = 0;
	bool resizable = true;
	bool fullscreen = false;
	bool minimized = false;
	bool textInputActive = false;
	bool timerPeriodRaised = false;
	HIMC imeContext = nullptr;
	wchar_t pendingHighSurrogate = 0;
	WPARAM pendingWheelDelta = 0;

	bool mouseTracking = false;
	std::deque<PlatformEvent> events;

	CursorHandle* currentCursor = nullptr;

	std::string basePath;
	bool basePathValid = false;

	HDC glDC = nullptr;
	HGLRC glContext = nullptr;
	HFONT font = nullptr;

	HMODULE vulkanModule = nullptr;
	void* vulkanGetInstanceProcAddr = nullptr;
	bool vulkanLoadAttempted = false;

	DWORD windowThreadId = 0;

	static LRESULT CALLBACK WindowProc(HWND theWindow, UINT theMessage, WPARAM theWParam, LPARAM theLParam);
	LRESULT HandleMessage(HWND theWindow, UINT theMessage, WPARAM theWParam, LPARAM theLParam);
	void Push(PlatformEvent&& theEvent) { events.push_back(std::move(theEvent)); }
	std::string CurrentTitle() const;
};

std::string Win32PlatformBackend::Impl::CurrentTitle() const
{
	return {};
}

LRESULT CALLBACK Win32PlatformBackend::Impl::WindowProc(HWND theWindow, UINT theMessage, WPARAM theWParam, LPARAM theLParam)
{
	Impl* aThis = nullptr;
	if (theMessage == WM_NCCREATE)
	{
		const auto* aCreate = reinterpret_cast<const CREATESTRUCTW*>(theLParam);
		aThis = static_cast<Impl*>(aCreate->lpCreateParams);
		SetWindowLongPtrW(theWindow, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(aThis));
		if (aThis != nullptr)
			aThis->hwnd = theWindow;
	}
	else
	{
		aThis = reinterpret_cast<Impl*>(GetWindowLongPtrW(theWindow, GWLP_USERDATA));
	}
	if (aThis == nullptr)
		return DefWindowProcW(theWindow, theMessage, theWParam, theLParam);
	return aThis->HandleMessage(theWindow, theMessage, theWParam, theLParam);
}

LRESULT Win32PlatformBackend::Impl::HandleMessage(HWND theWindow, UINT theMessage, WPARAM theWParam, LPARAM theLParam)
{
	switch (theMessage)
	{
		case WM_CLOSE:
		{
			PlatformEvent anEvent;
			anEvent.type = PlatformEventType::CloseRequested;
			Push(std::move(anEvent));
			return 0;
		}
		case WM_SYSCOMMAND:
			if ((theWParam & 0xFFF0) == SC_CLOSE)
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::CloseRequested;
				Push(std::move(anEvent));
				return 0;
			}
			if ((theWParam & 0xFFF0) == SC_KEYMENU)
				return 0;
			return DefWindowProcW(theWindow, theMessage, theWParam, theLParam);
		case WM_PAINT:
		{
			PAINTSTRUCT aPaint{};
			BeginPaint(theWindow, &aPaint);
			EndPaint(theWindow, &aPaint);
			PlatformEvent anEvent;
			anEvent.type = PlatformEventType::WindowExposed;
			Push(std::move(anEvent));
			return 0;
		}
		case WM_ERASEBKGND:
			return 1;
		case WM_SIZE:
		{
			const int aNewWidth = LOWORD(theLParam);
			const int aNewHeight = HIWORD(theLParam);
			if (theWParam == SIZE_MINIMIZED)
			{
				if (!minimized)
				{
					minimized = true;
					PlatformEvent anEvent;
					anEvent.type = PlatformEventType::WindowMinimized;
					Push(std::move(anEvent));
				}
			}
			else
			{
				width = aNewWidth;
				height = aNewHeight;
				if (minimized)
				{
					minimized = false;
					PlatformEvent anEvent;
					anEvent.type = PlatformEventType::WindowRestored;
					Push(std::move(anEvent));
				}
				if (aNewWidth > 0 && aNewHeight > 0)
				{
					PlatformEvent anEvent;
					anEvent.type = PlatformEventType::WindowResized;
					anEvent.x = aNewWidth;
					anEvent.y = aNewHeight;
					Push(std::move(anEvent));
				}
			}
			return 0;
		}
		case WM_SETFOCUS:
		{
			PlatformEvent anEvent;
			anEvent.type = PlatformEventType::WindowFocusGained;
			Push(std::move(anEvent));
			return 0;
		}
		case WM_KILLFOCUS:
		{
			PlatformEvent anEvent;
			anEvent.type = PlatformEventType::WindowFocusLost;
			Push(std::move(anEvent));
			return 0;
		}
		case WM_ACTIVATEAPP:
			// Focus transitions are handled by WM_SETFOCUS/WM_KILLFOCUS. Keep
			// activation app messages from falling into the default handler.
			if (theWParam != 0)
				return 0;
			break;
		case WM_SETCURSOR:
			if (LOWORD(theLParam) == HTCLIENT)
			{
				HCURSOR aCursor = currentCursor != nullptr ? currentCursor->handle : LoadCursorW(nullptr, IDC_ARROW);
				::SetCursor(aCursor);
				return TRUE;
			}
			break;
		case WM_MOUSEMOVE:
		{
			if (!mouseTracking)
			{
				TRACKMOUSEEVENT aTrack{ sizeof(aTrack), TME_LEAVE, theWindow, 0 };
				TrackMouseEvent(&aTrack);
				mouseTracking = true;
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::MouseEnter;
				anEvent.x = GET_X_LPARAM(theLParam);
				anEvent.y = GET_Y_LPARAM(theLParam);
				Push(std::move(anEvent));
			}
			PlatformEvent anEvent;
			anEvent.type = PlatformEventType::MouseMove;
			anEvent.x = GET_X_LPARAM(theLParam);
			anEvent.y = GET_Y_LPARAM(theLParam);
			Push(std::move(anEvent));
			return 0;
		}
		case WM_MOUSELEAVE:
			mouseTracking = false;
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::MouseLeave;
				Push(std::move(anEvent));
			}
			return 0;
		case WM_LBUTTONDOWN:
		case WM_RBUTTONDOWN:
		case WM_MBUTTONDOWN:
		case WM_LBUTTONDBLCLK:
		case WM_RBUTTONDBLCLK:
		case WM_MBUTTONDBLCLK:
		{
			PlatformEvent anEvent;
			anEvent.type = PlatformEventType::MouseButtonDown;
			anEvent.x = GET_X_LPARAM(theLParam);
			anEvent.y = GET_Y_LPARAM(theLParam);
			if (theMessage == WM_LBUTTONDOWN || theMessage == WM_LBUTTONDBLCLK)
				anEvent.button = PlatformMouseButton::Left;
			else if (theMessage == WM_RBUTTONDOWN || theMessage == WM_RBUTTONDBLCLK)
				anEvent.button = PlatformMouseButton::Right;
			else
				anEvent.button = PlatformMouseButton::Middle;
			anEvent.clicks = (theMessage == WM_LBUTTONDBLCLK || theMessage == WM_RBUTTONDBLCLK || theMessage == WM_MBUTTONDBLCLK) ? 2 : 1;
			SetCapture(theWindow);
			Push(std::move(anEvent));
			return 0;
		}
		case WM_LBUTTONUP:
		case WM_RBUTTONUP:
		case WM_MBUTTONUP:
		{
			PlatformEvent anEvent;
			anEvent.type = PlatformEventType::MouseButtonUp;
			anEvent.x = GET_X_LPARAM(theLParam);
			anEvent.y = GET_Y_LPARAM(theLParam);
			if (theMessage == WM_LBUTTONUP)
				anEvent.button = PlatformMouseButton::Left;
			else if (theMessage == WM_RBUTTONUP)
				anEvent.button = PlatformMouseButton::Right;
			else
				anEvent.button = PlatformMouseButton::Middle;
			ReleaseCapture();
			Push(std::move(anEvent));
			return 0;
		}
		case WM_MOUSEWHEEL:
		{
			pendingWheelDelta += static_cast<WPARAM>(static_cast<short>(HIWORD(theWParam)));
			const int aSteps = static_cast<int>(static_cast<short>(pendingWheelDelta)) / WHEEL_DELTA;
			if (aSteps != 0)
			{
				pendingWheelDelta -= static_cast<WPARAM>(aSteps * WHEEL_DELTA);
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::MouseWheel;
				anEvent.delta = aSteps;
				Push(std::move(anEvent));
			}
			return 0;
		}
		case WM_KEYDOWN:
		case WM_SYSKEYDOWN:
		case WM_KEYUP:
		case WM_SYSKEYUP:
		{
			PlatformEvent anEvent;
			anEvent.type = (theMessage == WM_KEYDOWN || theMessage == WM_SYSKEYDOWN)
				? PlatformEventType::KeyDown
				: PlatformEventType::KeyUp;
			anEvent.key = VirtualKeyToKeyCode(theWParam);
			anEvent.nativeKey = static_cast<uint32_t>(theWParam);
			anEvent.modifiers = CurrentKeyModifiers();
			anEvent.repeat = theMessage == WM_KEYDOWN || theMessage == WM_SYSKEYDOWN
				? (theLParam & (1 << 30)) != 0
				: false;
			Push(std::move(anEvent));
			if (theMessage == WM_SYSKEYDOWN || theMessage == WM_SYSKEYUP)
				return DefWindowProcW(theWindow, theMessage, theWParam, theLParam);
			return 0;
		}
		case WM_CHAR:
		case WM_IME_CHAR:
		{
			if ((textInputActive || PvzpImGuiHost::IsCapturingText()) && theWParam >= 0x20 && theWParam != 0x7F)
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::TextInput;
				AppendUtf16CodeUnit(anEvent.text, static_cast<wchar_t>(theWParam), pendingHighSurrogate);
				if (!anEvent.text.empty())
					Push(std::move(anEvent));
			}
			return 0;
		}
		case WM_SYSCHAR:
			return 0;
		case WM_CAPTURECHANGED:
			break;
		case WM_NCDESTROY:
			SetWindowLongPtrW(theWindow, GWLP_USERDATA, 0);
			hwnd = nullptr;
			break;
		default:
			break;
	}
	return DefWindowProcW(theWindow, theMessage, theWParam, theLParam);
}

Win32PlatformBackend::Win32PlatformBackend()
	: mImpl(std::make_unique<Impl>())
{
}

Win32PlatformBackend::~Win32PlatformBackend()
{
	Shutdown();
}

PlatformBackendKind Win32PlatformBackend::GetKind() const
{
	return PlatformBackendKind::Win32;
}

const char* Win32PlatformBackend::GetName() const
{
	return "Win32";
}

PlatformCapabilities Win32PlatformBackend::GetCapabilities() const
{
	PlatformCapabilities aCapabilities;
	aCapabilities.windowedModeSupported = true;
	aCapabilities.pausesOnFocusLost = false;
	aCapabilities.desktopOpenGLContext = true;
	aCapabilities.softwareFocusOverlay = true;
	return aCapabilities;
}

bool Win32PlatformBackend::Init()
{
	mImpl->instance = GetModuleHandleW(nullptr);
	if (!mImpl->timerPeriodRaised && timeBeginPeriod(1) == TIMERR_NOERROR)
		mImpl->timerPeriodRaised = true;

	// Opt into physical-pixel client coordinates on high-DPI displays. This
	// mirrors SDL_WINDOW_HIGH_PIXEL_DENSITY and keeps render resolution sharp.
	// Load dynamically so older Windows versions still start.
	using SetDpiAwarenessContextProc = BOOL(WINAPI*)(HANDLE);
	using SetProcessDpiAwareProc = BOOL(WINAPI*)();
	const HMODULE aUser32 = GetModuleHandleW(L"user32.dll");
	if (aUser32 != nullptr)
	{
		auto aSetContext = reinterpret_cast<SetDpiAwarenessContextProc>(GetProcAddress(aUser32, "SetProcessDpiAwarenessContext"));
		if (aSetContext != nullptr)
		{
			// DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
			aSetContext(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));
		}
		else if (auto aSetAware = reinterpret_cast<SetProcessDpiAwareProc>(GetProcAddress(aUser32, "SetProcessDPIAware")))
		{
			aSetAware();
		}
	}

	WNDCLASSEXW aClass{};
	aClass.cbSize = sizeof(aClass);
	aClass.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC | CS_DBLCLKS;
	aClass.lpfnWndProc = &Impl::WindowProc;
	aClass.hInstance = mImpl->instance;
	aClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	aClass.hIcon = LoadIconW(mImpl->instance, MAKEINTRESOURCEW(1));
	if (aClass.hIcon == nullptr)
		aClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
	aClass.hIconSm = aClass.hIcon;
	aClass.lpszClassName = kWindowClassName;
	if (aClass.hIcon == nullptr)
		aClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
	if (aClass.hIconSm == nullptr)
		aClass.hIconSm = aClass.hIcon;

	WNDCLASSEXW anExisting{};
	anExisting.cbSize = sizeof(anExisting);
	if (!GetClassInfoExW(mImpl->instance, kWindowClassName, &anExisting))
	{
		if (!RegisterClassExW(&aClass))
		{
			LogErrorLn("Win32: RegisterClassExW failed: {}", GetLastError());
			return false;
		}
	}

	return true;
}

void Win32PlatformBackend::Shutdown()
{
	if (mImpl == nullptr)
		return;
	if (mImpl->timerPeriodRaised)
	{
		timeEndPeriod(1);
		mImpl->timerPeriodRaised = false;
	}
	DestroyWindow();
	UnloadVulkanLoader();
	mImpl->events.clear();
}

uint64_t Win32PlatformBackend::GetTicksMs()
{
	return static_cast<uint64_t>(GetTickCount());
}

int64_t Win32PlatformBackend::GetPerformanceCounter()
{
	LARGE_INTEGER aValue{};
	QueryPerformanceCounter(&aValue);
	return aValue.QuadPart;
}

int64_t Win32PlatformBackend::GetPerformanceFrequency()
{
	LARGE_INTEGER aValue{};
	QueryPerformanceFrequency(&aValue);
	return aValue.QuadPart;
}

void Win32PlatformBackend::SleepMs(uint32_t theMilliseconds)
{
	if (theMilliseconds == 0)
	{
		SwitchToThread();
		return;
	}

	// Sleep() is not interrupted by input. Wait on the message queue instead,
	// so mouse/keyboard messages wake the game loop immediately and the next
	// draw can apply the latest input without waiting out the frame interval.
	if (mImpl != nullptr && mImpl->hwnd != nullptr)
	{
		const DWORD aResult = MsgWaitForMultipleObjects(0, nullptr, FALSE, theMilliseconds, QS_ALLINPUT);
		if (aResult != WAIT_FAILED)
			return;
	}
	Sleep(theMilliseconds);
}

bool Win32PlatformBackend::CreateWindow(const PlatformWindowDesc& theDesc)
{
	if (mImpl->hwnd != nullptr)
		DestroyWindow();

	mImpl->width = theDesc.width;
	mImpl->height = theDesc.height;
	mImpl->resizable = theDesc.resizable;
	mImpl->fullscreen = false;
	mImpl->minimized = false;
	mImpl->events.clear();
	mImpl->mouseTracking = false;
	mImpl->pendingWheelDelta = 0;
	mImpl->pendingHighSurrogate = 0;

	const DWORD aStyle = WS_VISIBLE | (theDesc.resizable ? kDefaultWindowStyle : kNonResizableWindowStyle);
	RECT aRect{ 0, 0, theDesc.width, theDesc.height };
	AdjustWindowRectEx(&aRect, aStyle, FALSE, 0);

	const std::wstring aTitle = Utf8ToWide(theDesc.title);
	const HWND aWindow = CreateWindowExW(
		0,
		kWindowClassName,
		aTitle.c_str(),
		aStyle,
		CW_USEDEFAULT,
		CW_USEDEFAULT,
		aRect.right - aRect.left,
		aRect.bottom - aRect.top,
		nullptr,
		nullptr,
		mImpl->instance,
		mImpl.get());
	if (aWindow == nullptr)
	{
		LogErrorLn("Win32: CreateWindowExW failed: {}", GetLastError());
		return false;
	}

	mImpl->hwnd = aWindow;
	mImpl->windowedStyle = GetWindowLongPtrW(aWindow, GWL_STYLE);
	GetWindowRect(aWindow, &mImpl->windowedRect);
	mImpl->windowedStyleSaved = true;
	mImpl->width = theDesc.width;
	mImpl->height = theDesc.height;

	if (theDesc.fullscreen)
		SetWindowFullscreen(true);

	ShowWindow(aWindow, SW_SHOW);
	UpdateWindow(aWindow);
	return true;
}

void Win32PlatformBackend::DestroyWindow()
{
	if (mImpl == nullptr)
		return;
	if (mImpl->glContext != nullptr)
		DestroyOpenGLContext();
	if (mImpl->hwnd != nullptr)
	{
		HWND aWindow = mImpl->hwnd;
		mImpl->hwnd = nullptr;
		::DestroyWindow(aWindow);
	}
	mImpl->fullscreen = false;
	mImpl->minimized = false;
	mImpl->mouseTracking = false;
	mImpl->events.clear();
}

bool Win32PlatformBackend::HasWindow() const
{
	return mImpl != nullptr && mImpl->hwnd != nullptr;
}

void Win32PlatformBackend::SetWindowTitle(const std::string& theTitle)
{
	if (mImpl->hwnd == nullptr)
		return;
	SetWindowTextW(mImpl->hwnd, Utf8ToWide(theTitle).c_str());
}

void Win32PlatformBackend::SetWindowFullscreen(bool theFullscreen)
{
	if (mImpl->hwnd == nullptr || mImpl->fullscreen == theFullscreen)
		return;

	if (theFullscreen)
	{
		if (!mImpl->windowedStyleSaved)
		{
			mImpl->windowedStyle = GetWindowLongPtrW(mImpl->hwnd, GWL_STYLE);
			GetWindowRect(mImpl->hwnd, &mImpl->windowedRect);
			mImpl->windowedStyleSaved = true;
		}
		MONITORINFO aMonitorInfo{};
		aMonitorInfo.cbSize = sizeof(aMonitorInfo);
		GetMonitorInfoW(MonitorFromWindow(mImpl->hwnd, MONITOR_DEFAULTTONEAREST), &aMonitorInfo);
		SetWindowLongPtrW(mImpl->hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
		SetWindowPos(
			mImpl->hwnd,
			HWND_TOP,
			aMonitorInfo.rcMonitor.left,
			aMonitorInfo.rcMonitor.top,
			aMonitorInfo.rcMonitor.right - aMonitorInfo.rcMonitor.left,
			aMonitorInfo.rcMonitor.bottom - aMonitorInfo.rcMonitor.top,
			SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
		mImpl->fullscreen = true;
	}
	else
	{
		SetWindowLongPtrW(mImpl->hwnd, GWL_STYLE, mImpl->windowedStyle);
		SetWindowPos(
			mImpl->hwnd,
			HWND_TOP,
			mImpl->windowedRect.left,
			mImpl->windowedRect.top,
			mImpl->windowedRect.right - mImpl->windowedRect.left,
			mImpl->windowedRect.bottom - mImpl->windowedRect.top,
			SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
		mImpl->fullscreen = false;
	}
}

bool Win32PlatformBackend::IsWindowFullscreen() const
{
	return mImpl != nullptr && mImpl->fullscreen;
}

bool Win32PlatformBackend::IsWindowFocused() const
{
	return mImpl != nullptr && mImpl->hwnd != nullptr && GetFocus() == mImpl->hwnd;
}

void Win32PlatformBackend::GetWindowSize(int& theWidth, int& theHeight)
{
	if (mImpl->hwnd == nullptr)
	{
		theWidth = mImpl->width;
		theHeight = mImpl->height;
		return;
	}
	RECT aRect{};
	GetClientRect(mImpl->hwnd, &aRect);
	theWidth = aRect.right - aRect.left;
	theHeight = aRect.bottom - aRect.top;
}

void Win32PlatformBackend::GetDrawableSize(int& theWidth, int& theHeight)
{
	GetWindowSize(theWidth, theHeight);
}

void* Win32PlatformBackend::GetNativeWindowHandle()
{
	return mImpl->hwnd;
}

bool Win32PlatformBackend::PollEvent(PlatformEvent& theEvent)
{
	while (mImpl->events.empty())
	{
		MSG aMessage{};
		if (PeekMessageW(&aMessage, nullptr, 0, 0, PM_REMOVE) == FALSE)
			return false;

		if (aMessage.message == WM_QUIT)
		{
			PlatformEvent aQuit;
			aQuit.type = PlatformEventType::Quit;
			mImpl->events.push_back(std::move(aQuit));
		}
		else
		{
			TranslateMessage(&aMessage);
			DispatchMessageW(&aMessage);
		}
	}

	theEvent = std::move(mImpl->events.front());
	mImpl->events.pop_front();
	return true;
}

bool Win32PlatformBackend::HasPendingEvents()
{
	if (mImpl == nullptr)
		return false;
	if (!mImpl->events.empty())
		return true;
	MSG aMessage{};
	return PeekMessageW(&aMessage, nullptr, 0, 0, PM_NOREMOVE) != FALSE;
}

bool Win32PlatformBackend::IsTextInputActive() const
{
	return mImpl != nullptr && mImpl->textInputActive;
}

void Win32PlatformBackend::StartTextInput()
{
	if (mImpl->textInputActive)
		return;
	mImpl->textInputActive = true;
	if (mImpl->imeContext != nullptr && mImpl->hwnd != nullptr)
	{
		ImmAssociateContext(mImpl->hwnd, mImpl->imeContext);
		mImpl->imeContext = nullptr;
	}
}

void Win32PlatformBackend::StopTextInput()
{
	if (!mImpl->textInputActive)
		return;
	mImpl->textInputActive = false;
	if (mImpl->hwnd != nullptr)
	{
		HIMC aPrevious = ImmAssociateContext(mImpl->hwnd, nullptr);
		if (aPrevious != nullptr)
			mImpl->imeContext = aPrevious;
	}
}

void Win32PlatformBackend::SetTextInputArea(int theX, int theY, int theWidth, int theHeight)
{
	if (mImpl->hwnd == nullptr)
		return;
	HIMC aContext = ImmGetContext(mImpl->hwnd);
	if (aContext == nullptr)
		return;

	COMPOSITIONFORM aComposition{};
	aComposition.dwStyle = CFS_RECT;
	aComposition.ptCurrentPos = { theX, theY };
	aComposition.rcArea = { theX, theY, theX + theWidth, theY + theHeight };
	ImmSetCompositionWindow(aContext, &aComposition);

	CANDIDATEFORM aCandidate{};
	aCandidate.dwIndex = 0;
	aCandidate.dwStyle = CFS_CANDIDATEPOS;
	aCandidate.ptCurrentPos = { theX, theY };
	ImmSetCandidateWindow(aContext, &aCandidate);
	ImmReleaseContext(mImpl->hwnd, aContext);
}

void* Win32PlatformBackend::CreateSystemCursor(int theCursorNum)
{
	LPCWSTR aCursorName = IDC_ARROW;
	switch (theCursorNum)
	{
		case 1: aCursorName = IDC_HAND; break;             // CURSOR_HAND
		case 3: aCursorName = IDC_IBEAM; break;            // CURSOR_TEXT
		case 4: aCursorName = IDC_NO; break;               // CURSOR_CIRCLE_SLASH
		case 5: aCursorName = IDC_SIZEALL; break;          // CURSOR_SIZEALL
		case 6: aCursorName = IDC_SIZENESW; break;         // CURSOR_SIZENESW
		case 7: aCursorName = IDC_SIZENS; break;           // CURSOR_SIZENS
		case 8: aCursorName = IDC_SIZENWSE; break;         // CURSOR_SIZENWSE
		case 9: aCursorName = IDC_SIZEWE; break;           // CURSOR_SIZEWE
		case 10: aCursorName = IDC_WAIT; break;            // CURSOR_WAIT
		default: aCursorName = IDC_ARROW; break;
	}
	HCURSOR aCursor = LoadCursorW(nullptr, aCursorName);
	if (aCursor == nullptr)
		return nullptr;
	auto* aHandle = new CursorHandle{ aCursor, false };
	return aHandle;
}

void* Win32PlatformBackend::CreateCursorFromPixels(const uint32_t* theBits, int theWidth, int theHeight)
{
	if (theBits == nullptr || theWidth <= 0 || theHeight <= 0)
		return nullptr;

	BITMAPV5HEADER aHeader{};
	aHeader.bV5Size = sizeof(aHeader);
	aHeader.bV5Width = theWidth;
	aHeader.bV5Height = -theHeight;
	aHeader.bV5Planes = 1;
	aHeader.bV5BitCount = 32;
	aHeader.bV5Compression = BI_BITFIELDS;
	aHeader.bV5RedMask = 0x00FF0000;
	aHeader.bV5GreenMask = 0x0000FF00;
	aHeader.bV5BlueMask = 0x000000FF;
	aHeader.bV5AlphaMask = 0xFF000000;

	HDC aScreenDC = GetDC(nullptr);
	void* aPixels = nullptr;
	HBITMAP aColorBitmap = CreateDIBSection(aScreenDC, reinterpret_cast<const BITMAPINFO*>(&aHeader), DIB_RGB_COLORS, &aPixels, nullptr, 0);
	ReleaseDC(nullptr, aScreenDC);
	if (aColorBitmap == nullptr || aPixels == nullptr)
	{
		if (aColorBitmap != nullptr)
			DeleteObject(aColorBitmap);
		return nullptr;
	}
	std::memcpy(aPixels, theBits, static_cast<size_t>(theWidth) * theHeight * sizeof(uint32_t));

	// The AND mask stays zero (opaque); alpha in the color bitmap handles
	// transparency on modern Windows.
	HBITMAP aMaskBitmap = CreateBitmap(theWidth, theHeight, 1, 1, nullptr);
	if (aMaskBitmap == nullptr)
	{
		DeleteObject(aColorBitmap);
		return nullptr;
	}

	ICONINFO anIconInfo{};
	anIconInfo.fIcon = TRUE;
	anIconInfo.hbmMask = aMaskBitmap;
	anIconInfo.hbmColor = aColorBitmap;
	HICON aIcon = CreateIconIndirect(&anIconInfo);
	DeleteObject(aMaskBitmap);
	DeleteObject(aColorBitmap);
	if (aIcon == nullptr)
		return nullptr;
	auto* aHandle = new CursorHandle{ aIcon, true };
	return aHandle;
}

void Win32PlatformBackend::DestroyCursor(void* theCursor)
{
	if (theCursor == nullptr)
		return;
	auto* aHandle = static_cast<CursorHandle*>(theCursor);
	if (mImpl->currentCursor == aHandle)
		mImpl->currentCursor = nullptr;
	if (aHandle->destroy && aHandle->handle != nullptr)
		DestroyIcon(aHandle->handle);
	delete aHandle;
}

void Win32PlatformBackend::SetCursor(void* theCursor)
{
	mImpl->currentCursor = static_cast<CursorHandle*>(theCursor);
	if (mImpl->hwnd != nullptr)
	{
		HCURSOR aCursor = mImpl->currentCursor != nullptr ? mImpl->currentCursor->handle : LoadCursorW(nullptr, IDC_ARROW);
		::SetCursor(aCursor);
	}
}

void Win32PlatformBackend::SetCursorVisible(bool theVisible)
{
	static bool sCursorVisible = true;
	if (sCursorVisible == theVisible)
		return;
	while (ShowCursor(theVisible ? TRUE : FALSE) != (theVisible ? 0 : -1))
	{
		// ShowCursor returns the new display counter. Adjust until it reaches
		// the expected 0 (shown) or -1 (hidden) state.
		if (theVisible)
		{
			if (ShowCursor(TRUE) >= 0)
				break;
		}
		else
		{
			if (ShowCursor(FALSE) < 0)
				break;
		}
	}
	sCursorVisible = theVisible;
}

void Win32PlatformBackend::SetCursorPosition(int theX, int theY)
{
	if (mImpl == nullptr || mImpl->hwnd == nullptr)
		return;
	POINT aPoint{ theX, theY };
	if (!ClientToScreen(mImpl->hwnd, &aPoint))
		return;
	SetCursorPos(aPoint.x, aPoint.y);
}

void Win32PlatformBackend::SetClipboardText(const std::string& theText)
{
	if (mImpl->hwnd == nullptr)
		return;
	const std::wstring aWide = Utf8ToWide(theText);
	const size_t aBytes = (aWide.size() + 1) * sizeof(wchar_t);
	if (!OpenClipboard(mImpl->hwnd))
		return;
	EmptyClipboard();
	HGLOBAL aMemory = GlobalAlloc(GMEM_MOVEABLE, aBytes);
	if (aMemory != nullptr)
	{
		void* aDestination = GlobalLock(aMemory);
		if (aDestination != nullptr)
		{
			std::memcpy(aDestination, aWide.c_str(), aBytes);
			GlobalUnlock(aMemory);
			if (SetClipboardData(CF_UNICODETEXT, aMemory) == nullptr)
				GlobalFree(aMemory);
		}
		else
		{
			GlobalFree(aMemory);
		}
	}
	CloseClipboard();
}

std::string Win32PlatformBackend::GetClipboardText()
{
	if (mImpl->hwnd == nullptr || !OpenClipboard(mImpl->hwnd))
		return {};
	std::string aResult;
	if (HANDLE aData = GetClipboardData(CF_UNICODETEXT))
	{
		if (const wchar_t* aText = static_cast<const wchar_t*>(GlobalLock(aData)))
		{
			aResult = WideToUtf8(aText);
			GlobalUnlock(aData);
		}
	}
	CloseClipboard();
	return aResult;
}

void Win32PlatformBackend::ShowMessageBox(const std::string& theTitle, const std::string& theText)
{
	MessageBoxW(nullptr, Utf8ToWide(theText).c_str(), Utf8ToWide(theTitle).c_str(), MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

std::string Win32PlatformBackend::GetBasePath()
{
	if (!mImpl->basePathValid)
	{
		std::wstring aPath = GetModuleFileNameString();
		const size_t aSlash = aPath.find_last_of(L"\\/");
		if (aSlash != std::wstring::npos)
			aPath.resize(aSlash + 1);
		else
			aPath.clear();
		mImpl->basePath = WideToUtf8(aPath);
		mImpl->basePathValid = true;
	}
	return mImpl->basePath;
}

std::string Win32PlatformBackend::GetPrefPath(const std::string& theOrganization, const std::string& theApplication)
{
	wchar_t aFolder[MAX_PATH]{};
	if (SHGetFolderPathW(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr, SHGFP_TYPE_CURRENT, aFolder) != S_OK)
		return {};
	std::filesystem::path aPath(aFolder);
	aPath /= Utf8ToWide(theOrganization);
	aPath /= Utf8ToWide(theApplication);
	std::error_code anError;
	std::filesystem::create_directories(aPath, anError);
	std::string aResult = WideToUtf8(aPath.wstring());
	if (!aResult.empty() && aResult.back() != '\\' && aResult.back() != '/')
		aResult.push_back('\\');
	return aResult;
}

bool Win32PlatformBackend::CreateOpenGLContext()
{
	if (mImpl->hwnd == nullptr)
		return false;
	if (mImpl->glContext != nullptr)
		return true;

	HDC aDC = GetDC(mImpl->hwnd);
	if (aDC == nullptr)
		return false;

	PIXELFORMATDESCRIPTOR aPixelFormat{};
	aPixelFormat.nSize = sizeof(aPixelFormat);
	aPixelFormat.nVersion = 1;
	aPixelFormat.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	aPixelFormat.iPixelType = PFD_TYPE_RGBA;
	aPixelFormat.cColorBits = 32;
	aPixelFormat.cDepthBits = 24;
	aPixelFormat.cStencilBits = 8;
	aPixelFormat.iLayerType = PFD_MAIN_PLANE;
	const int aFormat = ChoosePixelFormat(aDC, &aPixelFormat);
	if (aFormat == 0 || !SetPixelFormat(aDC, aFormat, &aPixelFormat))
	{
		ReleaseDC(mImpl->hwnd, aDC);
		return false;
	}

	HGLRC aContext = wglCreateContext(aDC);
	if (aContext == nullptr)
	{
		ReleaseDC(mImpl->hwnd, aDC);
		return false;
	}
	if (!wglMakeCurrent(aDC, aContext))
	{
		wglDeleteContext(aContext);
		ReleaseDC(mImpl->hwnd, aDC);
		return false;
	}

	mImpl->glDC = aDC;
	mImpl->glContext = aContext;

	using SwapIntervalProc = BOOL(WINAPI*)(int);
	if (auto aSwapInterval = reinterpret_cast<SwapIntervalProc>(wglGetProcAddress("wglSwapIntervalEXT")))
		aSwapInterval(1);

	return true;
}

void Win32PlatformBackend::DestroyOpenGLContext()
{
	if (mImpl->glContext != nullptr)
	{
		wglMakeCurrent(nullptr, nullptr);
		wglDeleteContext(mImpl->glContext);
		mImpl->glContext = nullptr;
	}
	if (mImpl->glDC != nullptr)
	{
		if (mImpl->hwnd != nullptr)
			ReleaseDC(mImpl->hwnd, mImpl->glDC);
		mImpl->glDC = nullptr;
	}
}

void Win32PlatformBackend::SwapOpenGLBuffers()
{
	if (mImpl->glDC != nullptr)
		SwapBuffers(mImpl->glDC);
}

void* Win32PlatformBackend::GetOpenGLProcAddress(const char* theName)
{
	if (theName == nullptr)
		return nullptr;
	PROC aProc = wglGetProcAddress(theName);
	if (aProc == nullptr || aProc == reinterpret_cast<PROC>(1) || aProc == reinterpret_cast<PROC>(2)
		|| aProc == reinterpret_cast<PROC>(3) || aProc == reinterpret_cast<PROC>(-1))
	{
		aProc = GetProcAddress(GetModuleHandleW(L"opengl32.dll"), theName);
	}
	return reinterpret_cast<void*>(aProc);
}

bool Win32PlatformBackend::LoadVulkanLoader()
{
	if (mImpl->vulkanLoadAttempted)
		return mImpl->vulkanGetInstanceProcAddr != nullptr;
	mImpl->vulkanLoadAttempted = true;

	mImpl->vulkanModule = LoadLibraryA("vulkan-1.dll");
	if (mImpl->vulkanModule == nullptr)
		return false;
	mImpl->vulkanGetInstanceProcAddr = reinterpret_cast<void*>(GetProcAddress(mImpl->vulkanModule, "vkGetInstanceProcAddr"));
	if (mImpl->vulkanGetInstanceProcAddr == nullptr)
	{
		FreeLibrary(mImpl->vulkanModule);
		mImpl->vulkanModule = nullptr;
		return false;
	}
	return true;
}

void Win32PlatformBackend::UnloadVulkanLoader()
{
	if (mImpl->vulkanModule != nullptr)
	{
		FreeLibrary(mImpl->vulkanModule);
		mImpl->vulkanModule = nullptr;
	}
	mImpl->vulkanGetInstanceProcAddr = nullptr;
	mImpl->vulkanLoadAttempted = false;
}

void* Win32PlatformBackend::GetVulkanGetInstanceProcAddr()
{
	return mImpl->vulkanGetInstanceProcAddr;
}

const char* const* Win32PlatformBackend::GetVulkanInstanceExtensions(uint32_t* theCount)
{
	static const char* const aExtensions[] = {
		"VK_KHR_surface",
		"VK_KHR_win32_surface",
	};
	if (theCount != nullptr)
		*theCount = static_cast<uint32_t>(std::size(aExtensions));
	return aExtensions;
}

bool Win32PlatformBackend::CreateVulkanSurface(void* theInstance, uint64_t& theSurface)
{
#ifdef PVZP_HAVE_VULKAN
	if (mImpl->hwnd == nullptr || theInstance == nullptr || mImpl->vulkanGetInstanceProcAddr == nullptr)
		return false;

	using GetProcAddrProc = PFN_vkGetInstanceProcAddr;
	auto aGetProcAddr = reinterpret_cast<GetProcAddrProc>(mImpl->vulkanGetInstanceProcAddr);
	auto aCreateSurface = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(
		aGetProcAddr(reinterpret_cast<VkInstance>(theInstance), "vkCreateWin32SurfaceKHR"));
	if (aCreateSurface == nullptr)
		return false;

	VkWin32SurfaceCreateInfoKHR aSurfaceInfo{};
	aSurfaceInfo.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
	aSurfaceInfo.hinstance = mImpl->instance;
	aSurfaceInfo.hwnd = mImpl->hwnd;

	VkSurfaceKHR aSurface = VK_NULL_HANDLE;
	const VkResult aResult = aCreateSurface(reinterpret_cast<VkInstance>(theInstance), &aSurfaceInfo, nullptr, &aSurface);
	if (aResult != VK_SUCCESS)
		return false;
	theSurface = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(aSurface));
	return true;
#else
	(void)theInstance;
	(void)theSurface;
	return false;
#endif
}

void Win32PlatformBackend::DestroyVulkanSurface(void* theInstance, uint64_t theSurface)
{
#ifdef PVZP_HAVE_VULKAN
	if (theInstance == nullptr || theSurface == 0 || mImpl->vulkanGetInstanceProcAddr == nullptr)
		return;
	auto aGetProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(mImpl->vulkanGetInstanceProcAddr);
	auto aDestroySurface = reinterpret_cast<PFN_vkDestroySurfaceKHR>(
		aGetProcAddr(reinterpret_cast<VkInstance>(theInstance), "vkDestroySurfaceKHR"));
	if (aDestroySurface != nullptr)
		aDestroySurface(reinterpret_cast<VkInstance>(theInstance), reinterpret_cast<VkSurfaceKHR>(static_cast<uintptr_t>(theSurface)), nullptr);
#else
	(void)theInstance;
	(void)theSurface;
#endif
}

SoundManager* Win32PlatformBackend::CreateSoundManager()
{
	return CreateSoftwareSoundManager();
}

MusicInterface* Win32PlatformBackend::CreateMusicInterface(SoundManager* theSoundManager)
{
	return CreateSoftwareMusicInterface(theSoundManager);
}

void Win32PlatformBackend::SetAudioPaused(bool thePaused)
{
	SetSoftwareAudioPaused(thePaused);
}

} // namespace Sexy

#else

// This file only implements the Windows platform backend.

#endif
