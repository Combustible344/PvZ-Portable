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

#include <algorithm>
#include <cmath>

#include "SexyAppBase.h"
#include "graphics/RenderInterface.h"
#include "graphics/RenderImage.h"
#include "widget/WidgetManager.h"
#include "misc/KeyCodes.h"
#include "platform/GamepadManager.h"
#include "platform/GamepadFocus.h"
#include "platform/Platform.h"
#include "Plugin/PvzpImGuiHost.h"

using namespace Sexy;

namespace
{

// These values are the Windows virtual keys for the punctuation keys which
// have no dedicated KeyCode entry. They are only used for the replay viewer
// shortcuts and for synthesizing legacy KeyChar hotkeys.
constexpr uint32_t NATIVE_KEY_OEM_PLUS = 0xBB;
constexpr uint32_t NATIVE_KEY_OEM_COMMA = 0xBC;
constexpr uint32_t NATIVE_KEY_OEM_MINUS = 0xBD;
constexpr uint32_t NATIVE_KEY_OEM_PERIOD = 0xBE;
constexpr uint32_t NATIVE_KEY_OEM_1 = 0xBA;
constexpr uint32_t NATIVE_KEY_OEM_2 = 0xBF;
constexpr uint32_t NATIVE_KEY_OEM_3 = 0xC0;
constexpr uint32_t NATIVE_KEY_OEM_4 = 0xDB;
constexpr uint32_t NATIVE_KEY_OEM_5 = 0xDC;
constexpr uint32_t NATIVE_KEY_OEM_6 = 0xDD;
constexpr uint32_t NATIVE_KEY_OEM_7 = 0xDE;

bool SynthesizeAsciiCharFromKeyDown(const PlatformEvent& theEvent, char& theChar)
{
	theChar = 0;

	const bool aHasCtrl = (theEvent.modifiers & PLATFORM_KEYMOD_CTRL) != 0;
	const bool aHasAlt = (theEvent.modifiers & PLATFORM_KEYMOD_ALT) != 0;
	const bool aHasGui = (theEvent.modifiers & PLATFORM_KEYMOD_GUI) != 0;
	const bool aHasShift = (theEvent.modifiers & PLATFORM_KEYMOD_SHIFT) != 0;
	const bool aTextInputActive = GetPlatform()->IsTextInputActive();

	if (aHasAlt || aHasGui)
		return false;

	const KeyCode aKey = theEvent.key;
	if (aKey >= 'A' && aKey <= 'Z')
	{
		if (aHasCtrl)
		{
			theChar = static_cast<char>(aKey - 'A' + 1);
			return true;
		}
		if (aTextInputActive)
			return false;
		theChar = static_cast<char>(aHasShift ? aKey : aKey - 'A' + 'a');
		return true;
	}

	if (aHasCtrl || aTextInputActive)
		return false;

	if (aKey >= '0' && aKey <= '9')
	{
		constexpr const char kShiftedDigits[] = ")!@#$%^&*(";
		theChar = aHasShift ? kShiftedDigits[aKey - '0'] : static_cast<char>(aKey);
		return true;
	}

	const uint32_t aNative = theEvent.nativeKey;
	switch (aNative)
	{
		case 0x6A: theChar = '*'; return true; // VK_MULTIPLY
		case 0x6B: theChar = '+'; return true; // VK_ADD
		case 0x6D: theChar = '-'; return true; // VK_SUBTRACT
		case 0x6E: theChar = '.'; return true; // VK_DECIMAL
		case 0x6F: theChar = '/'; return true; // VK_DIVIDE
		case NATIVE_KEY_OEM_MINUS: theChar = aHasShift ? '_' : '-'; return true;
		case NATIVE_KEY_OEM_PLUS: theChar = aHasShift ? '+' : '='; return true;
		case NATIVE_KEY_OEM_4: theChar = aHasShift ? '{' : '['; return true;
		case NATIVE_KEY_OEM_6: theChar = aHasShift ? '}' : ']'; return true;
		case NATIVE_KEY_OEM_5: theChar = aHasShift ? '|' : '\\'; return true;
		case NATIVE_KEY_OEM_1: theChar = aHasShift ? ':' : ';'; return true;
		case NATIVE_KEY_OEM_7: theChar = aHasShift ? '"' : '\''; return true;
		case NATIVE_KEY_OEM_COMMA: theChar = aHasShift ? '<' : ','; return true;
		case NATIVE_KEY_OEM_PERIOD: theChar = aHasShift ? '>' : '.'; return true;
		case NATIVE_KEY_OEM_2: theChar = aHasShift ? '?' : '/'; return true;
		case NATIVE_KEY_OEM_3: theChar = aHasShift ? '~' : '`'; return true;
		default: break;
	}

	if (aKey >= KEYCODE_NUMPAD0 && aKey <= KEYCODE_NUMPAD9)
	{
		theChar = static_cast<char>('0' + (aKey - KEYCODE_NUMPAD0));
		return true;
	}
	if (aKey == KEYCODE_SPACE)
	{
		theChar = ' ';
		return true;
	}

	return false;
}

} // namespace

void SexyAppBase::InitInput()
{
}

static void RecordDemoMousePosition(SexyAppBase* theApp, int theX, int theY)
{
	// stream coords are unsigned 12-bit; wrap so out-of-bounds clicks stay out of bounds
	theX &= 4095;
	theY &= 4095;

	int aDiffX = theX - theApp->mLastDemoMouseX;
	int aDiffY = theY - theApp->mLastDemoMouseY;

	if ((abs(aDiffX) < 32) && (abs(aDiffY) < 32))
	{
		if ((aDiffX != 0) || (aDiffY != 0))
		{
			theApp->WriteDemoTimingBlock();
			theApp->mDemoBuffer.WriteNumBits(1, 1);
			theApp->mDemoBuffer.WriteNumBits(0, 1);
			theApp->mDemoBuffer.WriteNumBits(aDiffX, 6);
			theApp->mDemoBuffer.WriteNumBits(aDiffY, 6);
		}
	}
	else
	{
		theApp->WriteDemoTimingBlock();
		theApp->mDemoBuffer.WriteNumBits(0, 1);
		theApp->mDemoBuffer.WriteNumBits(DEMO_MOUSE_POSITION, 5);
		theApp->mDemoBuffer.WriteNumBits(theX, 12);
		theApp->mDemoBuffer.WriteNumBits(theY, 12);
	}

	theApp->mLastDemoMouseX = theX;
	theApp->mLastDemoMouseY = theY;
}

static int GetDemoMouseButton(PlatformMouseButton theButton, bool theDoubleClick)
{
	if (theDoubleClick)
		return theButton == PlatformMouseButton::Left ? 2 : -2;
	if (theButton == PlatformMouseButton::Left)
		return 1;
	if (theButton == PlatformMouseButton::Right)
		return -1;
	return 3;
}

// Records input events into the demo stream, mirroring the formats read by ProcessDemo.
static void RecordDemoEvent(SexyAppBase* theApp, const PlatformEvent& theEvent)
{
	switch (theEvent.type)
	{
		case PlatformEventType::EnterBackground:
		case PlatformEventType::EnterForeground:
			theApp->WriteDemoTimingBlock();
			theApp->mDemoBuffer.WriteNumBits(0, 1);
			theApp->mDemoBuffer.WriteNumBits(DEMO_SIZE, 5);
			theApp->mDemoBuffer.WriteBoolean(theEvent.type == PlatformEventType::EnterBackground);
			break;

		case PlatformEventType::WindowMinimized:
		case PlatformEventType::WindowRestored:
			theApp->WriteDemoTimingBlock();
			theApp->mDemoBuffer.WriteNumBits(0, 1);
			theApp->mDemoBuffer.WriteNumBits(DEMO_SIZE, 5);
			theApp->mDemoBuffer.WriteBoolean(theEvent.type == PlatformEventType::WindowMinimized);
			break;

		case PlatformEventType::WindowFocusGained:
		case PlatformEventType::WindowFocusLost:
			theApp->WriteDemoTimingBlock();
			theApp->mDemoBuffer.WriteNumBits(0, 1);
			theApp->mDemoBuffer.WriteNumBits(DEMO_ACTIVATE_APP, 5);
			theApp->mDemoBuffer.WriteNumBits(theEvent.type == PlatformEventType::WindowFocusGained ? 1 : 0, 1);
			break;

		case PlatformEventType::MouseEnter:
		case PlatformEventType::MouseLeave:
		{
			const bool aMouseIn = theEvent.type == PlatformEventType::MouseEnter;
			if (theApp->mMouseIn != aMouseIn)
			{
				theApp->WriteDemoTimingBlock();
				theApp->mDemoBuffer.WriteNumBits(0, 1);
				theApp->mDemoBuffer.WriteNumBits(aMouseIn ? DEMO_MOUSE_ENTER : DEMO_MOUSE_EXIT, 5);
			}
			break;
		}

		case PlatformEventType::MouseMove:
		case PlatformEventType::MouseButtonDown:
		case PlatformEventType::MouseButtonUp:
		{
			int x = theEvent.x;
			int y = theEvent.y;
			theApp->mWidgetManager->RemapMouse(x, y);

			RecordDemoMousePosition(theApp, x, y);

			if (theEvent.type != PlatformEventType::MouseMove)
			{
				const bool aDown = theEvent.type == PlatformEventType::MouseButtonDown;
				const int aBtnNum = GetDemoMouseButton(theEvent.button, aDown && theEvent.clicks == 2);

				theApp->WriteDemoTimingBlock();
				theApp->mDemoBuffer.WriteNumBits(1, 1);
				theApp->mDemoBuffer.WriteNumBits(1, 1);
				theApp->mDemoBuffer.WriteNumBits(aDown ? 1 : 0, 1);
				theApp->mDemoBuffer.WriteNumBits(aBtnNum, 3);
			}

			if (!theApp->mMouseIn)
			{
				theApp->WriteDemoTimingBlock();
				theApp->mDemoBuffer.WriteNumBits(0, 1);
				theApp->mDemoBuffer.WriteNumBits(DEMO_MOUSE_ENTER, 5);
			}
			break;
		}

		case PlatformEventType::MouseWheel:
			theApp->WriteDemoTimingBlock();
			theApp->mDemoBuffer.WriteNumBits(0, 1);
			theApp->mDemoBuffer.WriteNumBits(DEMO_MOUSE_WHEEL, 5);
			theApp->mDemoBuffer.WriteNumBits(std::clamp(theEvent.delta, -128, 127), 8);
			break;

		case PlatformEventType::KeyDown:
		{
			if (theApp->mAllowAltEnter &&
				!theEvent.repeat &&
				theEvent.key == KEYCODE_RETURN &&
				(theEvent.modifiers & PLATFORM_KEYMOD_ALT))
				break; // screen-mode toggle, not delivered to the widget manager

			theApp->WriteDemoTimingBlock();
			theApp->mDemoBuffer.WriteNumBits(0, 1);
			theApp->mDemoBuffer.WriteNumBits(DEMO_KEY_DOWN, 5);
			theApp->mDemoBuffer.WriteNumBits(static_cast<int>(theEvent.key), 8);

			char aChar = 0;
			if (SynthesizeAsciiCharFromKeyDown(theEvent, aChar))
			{
				theApp->WriteDemoTimingBlock();
				theApp->mDemoBuffer.WriteNumBits(0, 1);
				theApp->mDemoBuffer.WriteNumBits(DEMO_KEY_CHAR, 5);
				theApp->mDemoBuffer.WriteNumBits(0, 1);
				theApp->mDemoBuffer.WriteNumBits(aChar, 8);
			}
			break;
		}

		case PlatformEventType::KeyUp:
			theApp->WriteDemoTimingBlock();
			theApp->mDemoBuffer.WriteNumBits(0, 1);
			theApp->mDemoBuffer.WriteNumBits(DEMO_KEY_UP, 5);
			theApp->mDemoBuffer.WriteNumBits(static_cast<int>(theEvent.key), 8);
			break;

		case PlatformEventType::TextInput:
			if (!theEvent.text.empty()) // delivered via KeyText, so record the whole UTF-8 string
			{
				theApp->WriteDemoTimingBlock();
				theApp->mDemoBuffer.WriteNumBits(0, 1);
				theApp->mDemoBuffer.WriteNumBits(DEMO_KEY_TEXT, 5);
				theApp->mDemoBuffer.WriteString(theEvent.text);
			}
			break;

		default:
			break;
	}
}

bool SexyAppBase::StartTextInput([[maybe_unused]] std::string& theInput)
{
	if (GetPlatform() != nullptr)
		GetPlatform()->StartTextInput();
	return false;
}

void SexyAppBase::StopTextInput()
{
	if (GetPlatform() != nullptr)
		GetPlatform()->StopTextInput();
}

void SexyAppBase::SetTextInputRect(const Rect& theRect)
{
	const Rect& aLogical = mWidgetManager->mMouseDestRect;
	const Rect& aPresent = mWidgetManager->mMouseSourceRect; // presentation/window coordinates, inverse of RemapMouse
	if (aLogical.mWidth <= 0 || aLogical.mHeight <= 0)
		return;

	const int x = (theRect.mX - aLogical.mX) * aPresent.mWidth / aLogical.mWidth + aPresent.mX;
	const int y = (theRect.mY - aLogical.mY) * aPresent.mHeight / aLogical.mHeight + aPresent.mY;
	const int w = theRect.mWidth * aPresent.mWidth / aLogical.mWidth;
	const int h = theRect.mHeight * aPresent.mHeight / aLogical.mHeight;
	if (GetPlatform() != nullptr)
		GetPlatform()->SetTextInputArea(x, y, w, h);
}

bool SexyAppBase::ProcessDeferredMessages()
{
	PlatformBackend* aPlatform = GetPlatform();
	if (aPlatform == nullptr)
		return false;

	PlatformEvent event;
	if (aPlatform->PollEvent(event))
	{
		if ((mRecordingDemoBuffer) && (!mShutdown))
			RecordDemoEvent(this, event);

		if (mPlayingDemoBuffer)
		{
			// Input is replayed from the demo stream; only viewer-side window and playback controls are handled.
			switch (event.type)
			{
				case PlatformEventType::Quit:
				case PlatformEventType::CloseRequested:
					CloseRequestAsync();
					break;

				case PlatformEventType::WindowResized:
				case PlatformEventType::WindowPixelSizeChanged:
					mRenderInterface->UpdateViewport();
					mWidgetManager->Resize(mScreenBounds, mRenderInterface->mPresentationRect);
					mWidgetManager->MarkAllDirty();
					mHasPendingDraw = true;
					break;

				case PlatformEventType::WindowExposed:
				case PlatformEventType::WindowRestored:
					mWidgetManager->MarkAllDirty();
					mHasPendingDraw = true;
					break;

				case PlatformEventType::WindowSurfaceRecreated:
					if (mRenderInterface != nullptr)
					{
						mRenderInterface->RecreateSurface();
						mWidgetManager->Resize(mScreenBounds, mRenderInterface->mPresentationRect);
						mWidgetManager->MarkAllDirty();
						mHasPendingDraw = true;
					}
					break;

				case PlatformEventType::KeyDown:
					if (mAllowAltEnter &&
						!event.repeat &&
						event.key == KEYCODE_RETURN &&
						(event.modifiers & PLATFORM_KEYMOD_ALT))
					{
						mIsWindowed = IsFullscreen();
						SetFullscreen(!mIsWindowed);
						mHasPendingDraw = true;
						break;
					}
					if (event.modifiers & (PLATFORM_KEYMOD_CTRL | PLATFORM_KEYMOD_GUI | PLATFORM_KEYMOD_ALT))
						break;

					if (event.nativeKey == NATIVE_KEY_OEM_PERIOD || event.nativeKey == 0x6E /* VK_DECIMAL */
						|| event.key == KEYCODE_RIGHT)
					{
						if (mDemoPlayPaused)
						{
							mDemoStepCountdown = std::min(mDemoStepCountdown + 1, 100);
							mHasPendingDraw = true;
						}
						break;
					}
					if (!event.repeat)
					{
						const bool aMinus = event.nativeKey == NATIVE_KEY_OEM_MINUS || event.nativeKey == 0x6D /* VK_SUBTRACT */;
						const bool aPlus = event.nativeKey == NATIVE_KEY_OEM_PLUS || event.nativeKey == 0x6B /* VK_ADD */;
						if (event.key == KEYCODE_SPACE)
						{
							SetDemoPlayPaused(!mDemoPlayPaused);
						}
						else if (event.nativeKey == NATIVE_KEY_OEM_4 || aMinus)
						{
							if (mDemoPlaySpeed == 0.0)
								SetDemoPlaySpeed(1.0);
							else if (const double aSpeed = mDemoPlaySpeed * 0.5; aSpeed > 0.0)
								SetDemoPlaySpeed(aSpeed);
						}
						else if (event.nativeKey == NATIVE_KEY_OEM_6 || aPlus)
						{
							if (const double aSpeed = mDemoPlaySpeed * 2.0; mDemoPlaySpeed > 0.0 && std::isfinite(aSpeed))
								SetDemoPlaySpeed(aSpeed);
						}
						else if (event.nativeKey == '0' || event.nativeKey == 0x60 /* VK_NUMPAD0 */)
						{
							SetDemoPlaySpeed(mDemoPlaySpeed == 0.0 ? 1.0 : 0.0);
						}
					}
					break;

				default:
					break;
			}

			return aPlatform->HasPendingEvents();
		}

		switch (event.type)
		{
			case PlatformEventType::Quit:
			case PlatformEventType::CloseRequested:
				CloseRequestAsync();
				break;

			case PlatformEventType::EnterBackground:
				mMinimized = true;
				mGamepadFocus->Suspend();
				RehupFocus();
				break;

			case PlatformEventType::EnterForeground:
				mMinimized = false;
				RehupFocus();
				mWidgetManager->MarkAllDirty();
				break;

			case PlatformEventType::WindowResized:
			case PlatformEventType::WindowPixelSizeChanged:
				mRenderInterface->UpdateViewport();
				mWidgetManager->Resize(mScreenBounds, mRenderInterface->mPresentationRect);
				mWidgetManager->MarkAllDirty();
				break;

			case PlatformEventType::WindowSurfaceRecreated:
				if (mRenderInterface != nullptr)
				{
					mRenderInterface->RecreateSurface();
					mWidgetManager->Resize(mScreenBounds, mRenderInterface->mPresentationRect);
					mWidgetManager->MarkAllDirty();
					mHasPendingDraw = true;
				}
				break;

			case PlatformEventType::WindowMinimized:
				mMinimized = true;
				mGamepadFocus->Suspend();
				RehupFocus();
				break;

			case PlatformEventType::WindowRestored:
				mMinimized = false;
				RehupFocus();
				mWidgetManager->MarkAllDirty();
				break;

			case PlatformEventType::WindowFocusGained:
			case PlatformEventType::WindowFocusLost:
				mActive = event.type == PlatformEventType::WindowFocusGained;
				if (!mActive)
					mGamepadFocus->Suspend();
				RehupFocus();
				break;

			case PlatformEventType::MouseEnter:
				if (!mMouseIn)
				{
					int aX = event.x;
					int aY = event.y;
					mWidgetManager->RemapMouse(aX, aY);
					PvzpImGuiHost::OnMouseMove(
						static_cast<float>(aX - mWidgetManager->mMouseDestRect.mX),
						static_cast<float>(aY - mWidgetManager->mMouseDestRect.mY));
					mMouseIn = true;
					mWidgetManager->MouseMove(aX, aY);
					EnforceCursor();
				}
				break;

			case PlatformEventType::MouseLeave:
				PvzpImGuiHost::OnMouseLeave();
				if (mMouseIn)
				{
					mWidgetManager->MouseExit(mWidgetManager->mLastMouseX, mWidgetManager->mLastMouseY);
					mMouseIn = false;
					EnforceCursor();
				}
				break;

			case PlatformEventType::MouseWheel:
				mLastUserInputTick = mLastTimerTime;
				PvzpImGuiHost::OnMouseWheel(static_cast<float>(event.delta));
				if (PvzpImGuiHost::IsCapturingMouse())
				{
					// An ImGui-only mouse event still needs a frame to apply.
					mHasPendingDraw = true;
					break;
				}
				mWidgetManager->MouseWheel(event.delta);
				break;

			case PlatformEventType::MouseMove:
			{
				if (!mMouseIn)
					mMouseIn = true;

				int x = event.x;
				int y = event.y;
				mWidgetManager->RemapMouse(x, y);
				PvzpImGuiHost::OnMouseMove(
					static_cast<float>(x - mWidgetManager->mMouseDestRect.mX),
					static_cast<float>(y - mWidgetManager->mMouseDestRect.mY));
				if (PvzpImGuiHost::IsCapturingMouse())
				{
					// An ImGui-only mouse event still needs a frame to apply.
					mHasPendingDraw = true;
					break;
				}

				mLastUserInputTick = mLastTimerTime;
				mWidgetManager->MouseMove(x, y);
				break;
			}

			case PlatformEventType::MouseButtonDown:
			{
				if (!mMouseIn)
					mMouseIn = true;

				int x = event.x;
				int y = event.y;
				mWidgetManager->RemapMouse(x, y);

				PvzpImGuiHost::OnMouseMove(
					static_cast<float>(x - mWidgetManager->mMouseDestRect.mX),
					static_cast<float>(y - mWidgetManager->mMouseDestRect.mY));
				PvzpImGuiHost::OnMouseButton(
					event.button == PlatformMouseButton::Left ? 0 : event.button == PlatformMouseButton::Right ? 1 : 2, true);
				if (PvzpImGuiHost::IsCapturingMouse())
				{
					// An ImGui-only mouse event still needs a frame to apply.
					mHasPendingDraw = true;
					break;
				}

				mLastUserInputTick = mLastTimerTime;
				mWidgetManager->MouseMove(x, y);
				int btn = event.button == PlatformMouseButton::Left ? 1
					: event.button == PlatformMouseButton::Right ? -1 : 3;
				if (event.clicks == 2)
					btn = event.button == PlatformMouseButton::Left ? 2 : -2;

				mWidgetManager->MouseDown(x, y, btn);
				break;
			}

			case PlatformEventType::MouseButtonUp:
			{
				if (!mMouseIn)
					mMouseIn = true;

				int x = event.x;
				int y = event.y;
				mWidgetManager->RemapMouse(x, y);

				PvzpImGuiHost::OnMouseMove(
					static_cast<float>(x - mWidgetManager->mMouseDestRect.mX),
					static_cast<float>(y - mWidgetManager->mMouseDestRect.mY));
				PvzpImGuiHost::OnMouseButton(
					event.button == PlatformMouseButton::Left ? 0 : event.button == PlatformMouseButton::Right ? 1 : 2, false);
				if (PvzpImGuiHost::IsCapturingMouse())
				{
					// An ImGui-only mouse event still needs a frame to apply.
					mHasPendingDraw = true;
					break;
				}

				mLastUserInputTick = mLastTimerTime;
				mWidgetManager->MouseMove(x, y);
				const int btn = event.button == PlatformMouseButton::Left ? 1
					: event.button == PlatformMouseButton::Right ? -1 : 3;

				mWidgetManager->MouseUp(x, y, btn);
				break;
			}

			case PlatformEventType::KeyDown:
			{
				mLastUserInputTick = mLastTimerTime;
				if (PvzpImGuiHost::OnKeyDown(event.key, event.modifiers))
				{
					mHasPendingDraw = true;
					break;
				}

				if (mAllowAltEnter &&
					!event.repeat &&
					event.key == KEYCODE_RETURN &&
					(event.modifiers & PLATFORM_KEYMOD_ALT))
				{
					SwitchScreenMode(IsFullscreen());
					break;
				}

				mWidgetManager->KeyDown(event.key);

				char aSynthesizedChar = 0;
				if (SynthesizeAsciiCharFromKeyDown(event, aSynthesizedChar))
					mWidgetManager->KeyChar(aSynthesizedChar);
				break;
			}

			case PlatformEventType::KeyUp:
				mLastUserInputTick = mLastTimerTime;
				if (PvzpImGuiHost::OnKeyUp(event.key, event.modifiers))
				{
					mHasPendingDraw = true;
					break;
				}
				mWidgetManager->KeyUp(event.key);
				break;

			case PlatformEventType::TextInput:
				mLastUserInputTick = mLastTimerTime;
				if (PvzpImGuiHost::OnTextInput(std::string_view(event.text)))
				{
					mHasPendingDraw = true;
					break;
				}
				mWidgetManager->KeyText(std::string_view(event.text));
				break;

			default:
				break;
		}
	}

	if (!mPlayingDemoBuffer && mActive && !mMinimized && mGamepadManager != nullptr && mGamepadFocus != nullptr)
	{
		mGamepadManager->Update();
		mGamepadFocus->Update(mGamepadManager->GetPrimaryState());
	}

	return aPlatform->HasPendingEvents();
}
