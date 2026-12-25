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

#include "platform/android/AndroidPlatform.h"

#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <dlfcn.h>
#include <jni.h>
#include <time.h>
#include <unistd.h>

#ifdef PVZP_HAVE_VULKAN
#ifndef VK_USE_PLATFORM_ANDROID_KHR
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#include <vulkan/vulkan.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "misc/Log.h"
#include "sound/SoftwareAudio.h"
#include "sound/SoundManager.h"
#include "platform/Platform.h"

using namespace Sexy;

namespace
{

struct android_app* gAndroidApp = nullptr;
AndroidPlatformBackend* gAndroidBackend = nullptr;
bool RegisterAndroidJniMethods();
std::string JStringToUtf8(JNIEnv* theEnv, jstring theText);
jstring Utf8ToJString(JNIEnv* theEnv, const std::string& theText);

JNIEnv* AttachCurrentJniEnv(JavaVM* theVm, bool& theAttached)
{
	theAttached = false;
	JNIEnv* aEnv = nullptr;
	const jint aStatus = theVm->GetEnv(reinterpret_cast<void**>(&aEnv), JNI_VERSION_1_6);
	if (aStatus == JNI_EDETACHED)
	{
		if (theVm->AttachCurrentThread(&aEnv, nullptr) != JNI_OK)
			return nullptr;
		theAttached = true;
	}
	else if (aStatus != JNI_OK)
	{
		return nullptr;
	}
	return aEnv;
}

void CallActivityStaticVoid(const char* theMethod)
{
	if (gAndroidApp == nullptr || gAndroidApp->activity == nullptr)
		return;
	ANativeActivity* aActivity = gAndroidApp->activity;
	JavaVM* aVm = aActivity->vm;
	if (aVm == nullptr)
		return;

	JNIEnv* aEnv = nullptr;
	const jint aStatus = aVm->GetEnv(reinterpret_cast<void**>(&aEnv), JNI_VERSION_1_6);
	bool aAttached = false;
	if (aStatus == JNI_EDETACHED)
	{
		if (aVm->AttachCurrentThread(&aEnv, nullptr) != JNI_OK)
			return;
		aAttached = true;
	}
	else if (aStatus != JNI_OK)
	{
		return;
	}

	if (aEnv != nullptr && aActivity->clazz != nullptr)
	{
		jclass aClass = aEnv->GetObjectClass(aActivity->clazz);
		if (aClass != nullptr)
		{
			jmethodID aMethod = aEnv->GetStaticMethodID(aClass, theMethod, "()V");
			if (aMethod != nullptr)
				aEnv->CallStaticVoidMethod(aClass, aMethod);
			if (aEnv->ExceptionCheck())
				aEnv->ExceptionClear();
			aEnv->DeleteLocalRef(aClass);
		}
	}
	if (aAttached)
		aVm->DetachCurrentThread();
}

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

KeyCode AndroidKeyToKeyCode(int32_t theKey)
{
	if (theKey >= AKEYCODE_A && theKey <= AKEYCODE_Z)
		return static_cast<KeyCode>('A' + (theKey - AKEYCODE_A));
	if (theKey >= AKEYCODE_0 && theKey <= AKEYCODE_9)
		return static_cast<KeyCode>('0' + (theKey - AKEYCODE_0));

	switch (theKey)
	{
		case AKEYCODE_ENTER: return KEYCODE_RETURN;
		case AKEYCODE_DEL: return KEYCODE_BACK;
		case AKEYCODE_FORWARD_DEL: return KEYCODE_DELETE;
		case AKEYCODE_ESCAPE:
		case AKEYCODE_BACK: return KEYCODE_ESCAPE;
		case AKEYCODE_TAB: return KEYCODE_TAB;
		case AKEYCODE_SPACE: return KEYCODE_SPACE;
		case AKEYCODE_DPAD_LEFT: return KEYCODE_LEFT;
		case AKEYCODE_DPAD_RIGHT: return KEYCODE_RIGHT;
		case AKEYCODE_DPAD_UP: return KEYCODE_UP;
		case AKEYCODE_DPAD_DOWN: return KEYCODE_DOWN;
		case AKEYCODE_DPAD_CENTER: return KEYCODE_RETURN;
		case AKEYCODE_MOVE_HOME: return KEYCODE_HOME;
		case AKEYCODE_MOVE_END: return KEYCODE_END;
		case AKEYCODE_PAGE_UP: return KEYCODE_PRIOR;
		case AKEYCODE_PAGE_DOWN: return KEYCODE_NEXT;
		default: return KEYCODE_UNKNOWN;
	}
}

uint32_t AndroidMetaStateToModifiers(int32_t theMetaState)
{
	uint32_t aResult = 0;
	if (theMetaState & AMETA_SHIFT_ON)
		aResult |= PLATFORM_KEYMOD_SHIFT;
	if (theMetaState & AMETA_CTRL_ON)
		aResult |= PLATFORM_KEYMOD_CTRL;
	if (theMetaState & AMETA_ALT_ON)
		aResult |= PLATFORM_KEYMOD_ALT;
	if (theMetaState & AMETA_META_ON)
		aResult |= PLATFORM_KEYMOD_GUI;
	return aResult;
}

// Raw working state for one Android input device. Button presses can arrive
// both as key events and as hat axes; keep the sources separate until the
// final GamepadState is built so one does not clear the other.
struct AndroidGamepadInput
{
	int32_t deviceId = 0;
	std::array<bool, static_cast<size_t>(GamepadButton::Count)> keyButtons{};
	std::array<bool, static_cast<size_t>(GamepadButton::Count)> hatButtons{};
	std::array<float, static_cast<size_t>(GamepadAxis::Count)> axes{};
	std::array<float, static_cast<size_t>(GamepadTrigger::Count)> triggerAxes{};
	std::array<bool, static_cast<size_t>(GamepadTrigger::Count)> triggerButtons{};

	void Clear()
	{
		keyButtons.fill(false);
		hatButtons.fill(false);
		axes.fill(0.0f);
		triggerAxes.fill(0.0f);
		triggerButtons.fill(false);
	}
};

bool IsAndroidGamepadSource(int32_t theSource)
{
	return (theSource & AINPUT_SOURCE_GAMEPAD) != 0
		|| (theSource & AINPUT_SOURCE_JOYSTICK) != 0;
}

bool AndroidGamepadKeyToButton(int32_t theKey, GamepadButton& theButton)
{
	switch (theKey)
	{
		case AKEYCODE_BUTTON_A: theButton = GamepadButton::South; return true;
		case AKEYCODE_BUTTON_B: theButton = GamepadButton::East; return true;
		case AKEYCODE_BUTTON_X: theButton = GamepadButton::West; return true;
		case AKEYCODE_BUTTON_Y: theButton = GamepadButton::North; return true;
		case AKEYCODE_BUTTON_L1: theButton = GamepadButton::LeftBumper; return true;
		case AKEYCODE_BUTTON_R1: theButton = GamepadButton::RightBumper; return true;
		case AKEYCODE_BUTTON_SELECT:
		case AKEYCODE_BACK: theButton = GamepadButton::Back; return true;
		case AKEYCODE_BUTTON_START:
		case AKEYCODE_MENU: theButton = GamepadButton::Start; return true;
		case AKEYCODE_BUTTON_THUMBL: theButton = GamepadButton::LeftStick; return true;
		case AKEYCODE_BUTTON_THUMBR: theButton = GamepadButton::RightStick; return true;
		case AKEYCODE_DPAD_UP: theButton = GamepadButton::DpadUp; return true;
		case AKEYCODE_DPAD_DOWN: theButton = GamepadButton::DpadDown; return true;
		case AKEYCODE_DPAD_LEFT: theButton = GamepadButton::DpadLeft; return true;
		case AKEYCODE_DPAD_RIGHT: theButton = GamepadButton::DpadRight; return true;
		default: return false;
	}
}

bool AndroidGamepadKeyToTrigger(int32_t theKey, GamepadTrigger& theTrigger)
{
	switch (theKey)
	{
		case AKEYCODE_BUTTON_L2: theTrigger = GamepadTrigger::Left; return true;
		case AKEYCODE_BUTTON_R2: theTrigger = GamepadTrigger::Right; return true;
		default: return false;
	}
}

GamepadState BuildAndroidGamepadState(const AndroidGamepadInput& theInput)
{
	GamepadState aState;
	aState.id = static_cast<GamepadId>(theInput.deviceId);
	aState.connected = true;
	for (size_t i = 0; i < aState.buttons.size(); ++i)
		aState.buttons[i] = theInput.keyButtons[i] || theInput.hatButtons[i];
	aState.axes = theInput.axes;
	for (size_t i = 0; i < aState.triggers.size(); ++i)
		aState.triggers[i] = std::max(theInput.triggerAxes[i], theInput.triggerButtons[i] ? 1.0f : 0.0f);
	return aState;
}

// NativeActivity has no device-added/removed callback, so query the Java
// InputManager for the currently connected gamepad ids. AndroidPlatform.cpp
// converts those into the common GamepadState snapshots.
std::vector<int32_t> GetAndroidGamepadDeviceIds()
{
	std::vector<int32_t> aResult;
	if (gAndroidApp == nullptr || gAndroidApp->activity == nullptr || gAndroidApp->activity->vm == nullptr)
		return aResult;

	bool aAttached = false;
	JNIEnv* aEnv = AttachCurrentJniEnv(gAndroidApp->activity->vm, aAttached);
	if (aEnv == nullptr)
		return aResult;

	jclass aClass = aEnv->GetObjectClass(gAndroidApp->activity->clazz);
	if (aClass != nullptr)
	{
		jmethodID aMethod = aEnv->GetStaticMethodID(aClass, "getGamepadDeviceIds", "()[I");
		if (aMethod != nullptr)
		{
			auto aArray = static_cast<jintArray>(aEnv->CallStaticObjectMethod(aClass, aMethod));
			if (aEnv->ExceptionCheck())
				aEnv->ExceptionClear();
			if (aArray != nullptr)
			{
				const jsize aCount = aEnv->GetArrayLength(aArray);
				if (aCount > 0)
				{
					aResult.resize(static_cast<size_t>(aCount));
					aEnv->GetIntArrayRegion(aArray, 0, aCount, reinterpret_cast<jint*>(aResult.data()));
				}
				aEnv->DeleteLocalRef(aArray);
			}
		}
		else if (aEnv->ExceptionCheck())
		{
			aEnv->ExceptionClear();
		}
		aEnv->DeleteLocalRef(aClass);
	}
	if (aEnv->ExceptionCheck())
		aEnv->ExceptionClear();
	if (aAttached)
		gAndroidApp->activity->vm->DetachCurrentThread();
	return aResult;
}

} // namespace

namespace Sexy
{

void SetAndroidApp(android_app* theApp)
{
	gAndroidApp = theApp;
}

struct AndroidPlatformBackend::Impl
{
	android_app* app = nullptr;
	ANativeWindow* window = nullptr;
	bool resumed = false;
	bool focused = false;
	bool destroyed = false;
	bool windowInitialized = false;
	bool textInputActive = false;
	bool glContextRequested = false;
	bool audioPaused = false;
	bool backgroundPaused = false;
	bool touchActive = false;
	int32_t touchPointerId = -1;
	float lastTouchX = 0.0f;
	float lastTouchY = 0.0f;
	uint64_t lastTapTick = 0;
	int lastTapX = -1;
	int lastTapY = -1;
	std::deque<PlatformEvent> events;
	std::mutex eventMutex;
	std::vector<AndroidGamepadInput> gamepads;
	std::mutex gamepadMutex;

	EGLDisplay display = EGL_NO_DISPLAY;
	EGLConfig config = nullptr;
	EGLSurface surface = EGL_NO_SURFACE;
	EGLContext context = EGL_NO_CONTEXT;

	void* vulkanHandle = nullptr;
	void* vulkanGetInstanceProcAddr = nullptr;

	static void OnAppCmd(android_app* theApp, int32_t theCommand);
	static int32_t OnInputEvent(android_app* theApp, AInputEvent* theEvent);

	void PushEvent(PlatformEvent&& theEvent)
	{
		std::lock_guard aLock(eventMutex);
		events.push_back(std::move(theEvent));
	}
	void PumpEvents(int theTimeoutMs);
	void HandleAppCommand(int32_t theCommand);
	int32_t HandleInputEvent(AInputEvent* theEvent);
	void HandleGamepadKeyEvent(AInputEvent* theEvent, int32_t theDeviceId);
	void HandleGamepadMotionEvent(AInputEvent* theEvent, int32_t theDeviceId);
	void ClearGamepadInput();
	bool CreateWindowSurface();
	void DestroyWindowSurface();
	std::string DataPath() const;
};

void AndroidPlatformBackend::Impl::OnAppCmd(android_app* theApp, int32_t theCommand)
{
	if (theApp != nullptr && theApp->userData != nullptr)
		static_cast<Impl*>(theApp->userData)->HandleAppCommand(theCommand);
}

int32_t AndroidPlatformBackend::Impl::OnInputEvent(android_app* theApp, AInputEvent* theEvent)
{
	if (theApp != nullptr && theApp->userData != nullptr)
		return static_cast<Impl*>(theApp->userData)->HandleInputEvent(theEvent);
	return 0;
}

void AndroidPlatformBackend::Impl::HandleGamepadKeyEvent(AInputEvent* theEvent, int32_t theDeviceId)
{
	const int32_t aKeyCode = AKeyEvent_getKeyCode(theEvent);
	const bool aDown = AKeyEvent_getAction(theEvent) == AKEY_EVENT_ACTION_DOWN;

	std::lock_guard aLock(gamepadMutex);
	auto aIt = std::find_if(gamepads.begin(), gamepads.end(),
		[theDeviceId](const AndroidGamepadInput& theGamepad) { return theGamepad.deviceId == theDeviceId; });
	if (aIt == gamepads.end())
	{
		AndroidGamepadInput aGamepad;
		aGamepad.deviceId = theDeviceId;
		gamepads.push_back(aGamepad);
		aIt = std::prev(gamepads.end());
	}

	GamepadButton aButton;
	if (AndroidGamepadKeyToButton(aKeyCode, aButton))
	{
		aIt->keyButtons[GamepadButtonIndex(aButton)] = aDown;
		return;
	}

	GamepadTrigger aTrigger;
	if (AndroidGamepadKeyToTrigger(aKeyCode, aTrigger))
		aIt->triggerButtons[GamepadTriggerIndex(aTrigger)] = aDown;
}

void AndroidPlatformBackend::Impl::HandleGamepadMotionEvent(AInputEvent* theEvent, int32_t theDeviceId)
{
	std::lock_guard aLock(gamepadMutex);
	auto aIt = std::find_if(gamepads.begin(), gamepads.end(),
		[theDeviceId](const AndroidGamepadInput& theGamepad) { return theGamepad.deviceId == theDeviceId; });
	if (aIt == gamepads.end())
	{
		AndroidGamepadInput aGamepad;
		aGamepad.deviceId = theDeviceId;
		gamepads.push_back(aGamepad);
		aIt = std::prev(gamepads.end());
	}

	const float aLeftX = AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_X, 0);
	const float aLeftY = AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_Y, 0);
	const float aRightX = AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_Z, 0);
	const float aRightY = AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_RZ, 0);
	aIt->axes[GamepadAxisIndex(GamepadAxis::LeftX)] = std::clamp(aLeftX, -1.0f, 1.0f);
	aIt->axes[GamepadAxisIndex(GamepadAxis::LeftY)] = std::clamp(-aLeftY, -1.0f, 1.0f);
	aIt->axes[GamepadAxisIndex(GamepadAxis::RightX)] = std::clamp(aRightX, -1.0f, 1.0f);
	aIt->axes[GamepadAxisIndex(GamepadAxis::RightY)] = std::clamp(-aRightY, -1.0f, 1.0f);

	// Xbox-style devices expose LTRIGGER/RTRIGGER; generic joystick devices
	// sometimes report the same physical controls as BRAKE/GAS instead.
	const float aLeftTrigger = std::max(
		AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_LTRIGGER, 0),
		AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_BRAKE, 0));
	const float aRightTrigger = std::max(
		AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_RTRIGGER, 0),
		AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_GAS, 0));
	aIt->triggerAxes[GamepadTriggerIndex(GamepadTrigger::Left)] = std::clamp(aLeftTrigger, 0.0f, 1.0f);
	aIt->triggerAxes[GamepadTriggerIndex(GamepadTrigger::Right)] = std::clamp(aRightTrigger, 0.0f, 1.0f);

	const float aHatX = AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_HAT_X, 0);
	const float aHatY = AMotionEvent_getAxisValue(theEvent, AMOTION_EVENT_AXIS_HAT_Y, 0);
	aIt->hatButtons[GamepadButtonIndex(GamepadButton::DpadLeft)] = aHatX <= -0.5f;
	aIt->hatButtons[GamepadButtonIndex(GamepadButton::DpadRight)] = aHatX >= 0.5f;
	aIt->hatButtons[GamepadButtonIndex(GamepadButton::DpadUp)] = aHatY <= -0.5f;
	aIt->hatButtons[GamepadButtonIndex(GamepadButton::DpadDown)] = aHatY >= 0.5f;
}

void AndroidPlatformBackend::Impl::ClearGamepadInput()
{
	std::lock_guard aLock(gamepadMutex);
	for (AndroidGamepadInput& aGamepad : gamepads)
		aGamepad.Clear();
}

std::string AndroidPlatformBackend::Impl::DataPath() const
{
	if (app != nullptr && app->activity != nullptr)
	{
		if (app->activity->externalDataPath != nullptr)
			return std::string(app->activity->externalDataPath);
		if (app->activity->internalDataPath != nullptr)
			return std::string(app->activity->internalDataPath);
	}
	return "/sdcard/Android/data/io.github.wszqkzqk.pvzportable/files/";
}

void AndroidPlatformBackend::Impl::PumpEvents(int theTimeoutMs)
{
	if (app == nullptr)
		return;

	int aTimeout = theTimeoutMs;
	for (;;)
	{
		int aIdent = 0;
		int aEvents = 0;
		void* aData = nullptr;
		aIdent = ALooper_pollOnce(aTimeout, nullptr, &aEvents, &aData);
		if (aIdent == ALOOPER_POLL_TIMEOUT || aIdent < 0)
			break;

		if (aIdent == LOOPER_ID_MAIN || aIdent == LOOPER_ID_INPUT)
		{
			auto* aSource = static_cast<android_poll_source*>(aData);
			if (aSource != nullptr && aSource->process != nullptr)
				aSource->process(app, aSource);
		}
		if (app->destroyRequested)
			break;
		aTimeout = 0;
	}
}

void AndroidPlatformBackend::Impl::HandleAppCommand(int32_t theCommand)
{
	switch (theCommand)
	{
		case APP_CMD_INIT_WINDOW:
		{
			const bool aRecreated = windowInitialized;
			window = app != nullptr ? app->window : nullptr;
			if (window != nullptr)
			{
				windowInitialized = true;
				if (aRecreated)
				{
					PlatformEvent anEvent;
					anEvent.type = PlatformEventType::WindowSurfaceRecreated;
					PushEvent(std::move(anEvent));
				}
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::WindowResized;
				anEvent.x = ANativeWindow_getWidth(window);
				anEvent.y = ANativeWindow_getHeight(window);
				PushEvent(std::move(anEvent));
			}
			if (context != EGL_NO_CONTEXT && window != nullptr && surface == EGL_NO_SURFACE)
				CreateWindowSurface();
			break;
		}

		case APP_CMD_TERM_WINDOW:
			DestroyWindowSurface();
			window = nullptr;
			break;

		case APP_CMD_WINDOW_RESIZED:
		case APP_CMD_CONTENT_RECT_CHANGED:
		case APP_CMD_CONFIG_CHANGED:
			if (window != nullptr)
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::WindowResized;
				anEvent.x = ANativeWindow_getWidth(window);
				anEvent.y = ANativeWindow_getHeight(window);
				PushEvent(std::move(anEvent));
			}
			break;

		case APP_CMD_WINDOW_REDRAW_NEEDED:
		{
			PlatformEvent anEvent;
			anEvent.type = PlatformEventType::WindowExposed;
			PushEvent(std::move(anEvent));
			break;
		}

		case APP_CMD_GAINED_FOCUS:
			focused = true;
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::WindowFocusGained;
				PushEvent(std::move(anEvent));
			}
			break;

		case APP_CMD_LOST_FOCUS:
			focused = false;
			ClearGamepadInput();
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::WindowFocusLost;
				PushEvent(std::move(anEvent));
			}
			break;

		case APP_CMD_RESUME:
			resumed = true;
			backgroundPaused = false;
			SetSoftwareAudioPaused(audioPaused || backgroundPaused);
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::EnterForeground;
				PushEvent(std::move(anEvent));
			}
			break;

		case APP_CMD_PAUSE:
			resumed = false;
			ClearGamepadInput();
			backgroundPaused = true;
			SetSoftwareAudioPaused(audioPaused || backgroundPaused);
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::EnterBackground;
				PushEvent(std::move(anEvent));
			}
			break;

		case APP_CMD_DESTROY:
			destroyed = true;
			if (app != nullptr)
				app->destroyRequested = 1;
			{
				PlatformEvent anEvent;
				anEvent.type = PlatformEventType::CloseRequested;
				PushEvent(std::move(anEvent));
			}
			break;

		default:
			break;
	}
}

int32_t AndroidPlatformBackend::Impl::HandleInputEvent(AInputEvent* theEvent)
{
	if (theEvent == nullptr)
		return 0;

	if (IsAndroidGamepadSource(AInputEvent_getSource(theEvent)))
	{
		const int32_t aDeviceId = AInputEvent_getDeviceId(theEvent);
		if (AInputEvent_getType(theEvent) == AINPUT_EVENT_TYPE_KEY)
		{
			HandleGamepadKeyEvent(theEvent, aDeviceId);
			return 1;
		}
		if (AInputEvent_getType(theEvent) == AINPUT_EVENT_TYPE_MOTION)
		{
			HandleGamepadMotionEvent(theEvent, aDeviceId);
			return 1;
		}
	}

	if (AInputEvent_getType(theEvent) == AINPUT_EVENT_TYPE_KEY)
	{
		const int32_t aKeyCode = AKeyEvent_getKeyCode(theEvent);
		const int32_t anAction = AKeyEvent_getAction(theEvent);
		const KeyCode aKey = AndroidKeyToKeyCode(aKeyCode);
		const uint32_t aModifiers = AndroidMetaStateToModifiers(AKeyEvent_getMetaState(theEvent));

		if (anAction == AKEY_EVENT_ACTION_DOWN && textInputActive)
		{
			const int32_t aMetaState = AKeyEvent_getMetaState(theEvent);
			const bool aShift = (aMetaState & AMETA_SHIFT_ON) != 0;
			const bool aCaps = (aMetaState & AMETA_CAPS_LOCK_ON) != 0;
			char aChar = '\0';
			if (aKeyCode >= AKEYCODE_A && aKeyCode <= AKEYCODE_Z)
			{
				aChar = static_cast<char>('a' + (aKeyCode - AKEYCODE_A));
				if (aShift != aCaps)
					aChar = static_cast<char>(aChar - 'a' + 'A');
			}
			else if (aKeyCode >= AKEYCODE_0 && aKeyCode <= AKEYCODE_9)
			{
				constexpr char aShiftedDigits[] = ")!@#$%^&*(";
				aChar = aShift
					? aShiftedDigits[aKeyCode - AKEYCODE_0]
					: static_cast<char>('0' + (aKeyCode - AKEYCODE_0));
			}
			else if (aKeyCode == AKEYCODE_SPACE)
			{
				aChar = ' ';
			}
			if (aChar != '\0')
			{
				PlatformEvent aTextEvent;
				aTextEvent.type = PlatformEventType::TextInput;
				aTextEvent.text.assign(1, aChar);
				PushEvent(std::move(aTextEvent));
			}
		}

		PlatformEvent anEvent;
		anEvent.type = anAction == AKEY_EVENT_ACTION_UP ? PlatformEventType::KeyUp : PlatformEventType::KeyDown;
		anEvent.key = aKey;
		anEvent.nativeKey = static_cast<uint32_t>(aKeyCode);
		anEvent.modifiers = aModifiers;
		anEvent.repeat = AKeyEvent_getRepeatCount(theEvent) > 0;

		if (aKey != KEYCODE_UNKNOWN)
		{
			PushEvent(std::move(anEvent));
			return 1;
		}
		return 0;
	}

	if (AInputEvent_getType(theEvent) == AINPUT_EVENT_TYPE_MOTION)
	{
		const int32_t anAction = AMotionEvent_getAction(theEvent);
		const int32_t anActionMasked = anAction & AMOTION_EVENT_ACTION_MASK;
		const size_t aPointerIndex = static_cast<size_t>((anAction & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
			>> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
		const int32_t aPointerId = AMotionEvent_getPointerId(theEvent, aPointerIndex);

		if (anActionMasked == AMOTION_EVENT_ACTION_DOWN || anActionMasked == AMOTION_EVENT_ACTION_POINTER_DOWN)
		{
			if (touchActive)
				return 1;
			touchActive = true;
			touchPointerId = aPointerId;
			lastTouchX = AMotionEvent_getX(theEvent, aPointerIndex);
			lastTouchY = AMotionEvent_getY(theEvent, aPointerIndex);

			PlatformEvent aMove;
			aMove.type = PlatformEventType::MouseEnter;
			aMove.x = static_cast<int>(lastTouchX);
			aMove.y = static_cast<int>(lastTouchY);
			PushEvent(std::move(aMove));

			aMove.type = PlatformEventType::MouseMove;
			PushEvent(std::move(aMove));

			PlatformEvent aDown;
			aDown.type = PlatformEventType::MouseButtonDown;
			aDown.x = static_cast<int>(lastTouchX);
			aDown.y = static_cast<int>(lastTouchY);
			aDown.button = PlatformMouseButton::Left;
			aDown.clicks = 1;
			PushEvent(std::move(aDown));
			return 1;
		}

		if (touchActive && aPointerId == touchPointerId
			&& (anActionMasked == AMOTION_EVENT_ACTION_MOVE || anActionMasked == AMOTION_EVENT_ACTION_UP
				|| anActionMasked == AMOTION_EVENT_ACTION_POINTER_UP || anActionMasked == AMOTION_EVENT_ACTION_CANCEL))
		{
			lastTouchX = AMotionEvent_getX(theEvent, aPointerIndex);
			lastTouchY = AMotionEvent_getY(theEvent, aPointerIndex);

			PlatformEvent aMove;
			aMove.type = PlatformEventType::MouseMove;
			aMove.x = static_cast<int>(lastTouchX);
			aMove.y = static_cast<int>(lastTouchY);
			PushEvent(std::move(aMove));

			if (anActionMasked != AMOTION_EVENT_ACTION_MOVE)
			{
				PlatformEvent aUp;
				aUp.type = PlatformEventType::MouseButtonUp;
				aUp.x = aMove.x;
				aUp.y = aMove.y;
				aUp.button = PlatformMouseButton::Left;
				PushEvent(std::move(aUp));
				touchActive = false;
				touchPointerId = -1;
			}
			return 1;
		}
	}

	return 0;
}

bool AndroidPlatformBackend::Impl::CreateWindowSurface()
{
	if (window == nullptr || display == EGL_NO_DISPLAY || config == nullptr || context == EGL_NO_CONTEXT)
		return false;
	if (surface != EGL_NO_SURFACE)
		return true;

	surface = eglCreateWindowSurface(display, config, window, nullptr);
	if (surface == EGL_NO_SURFACE)
		return false;
	if (!eglMakeCurrent(display, surface, surface, context))
	{
		eglDestroySurface(display, surface);
		surface = EGL_NO_SURFACE;
		return false;
	}
	eglSwapInterval(display, 1);
	return true;
}

void AndroidPlatformBackend::Impl::DestroyWindowSurface()
{
	if (display == EGL_NO_DISPLAY)
		return;
	eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	if (surface != EGL_NO_SURFACE)
		eglDestroySurface(display, surface);
	surface = EGL_NO_SURFACE;
}

AndroidPlatformBackend::AndroidPlatformBackend()
	: mImpl(std::make_unique<Impl>())
{
}

AndroidPlatformBackend::~AndroidPlatformBackend()
{
	Shutdown();
}

PlatformBackendKind AndroidPlatformBackend::GetKind() const
{
	return PlatformBackendKind::Android;
}

const char* AndroidPlatformBackend::GetName() const
{
	return "Android";
}

PlatformCapabilities AndroidPlatformBackend::GetCapabilities() const
{
	PlatformCapabilities aCapabilities;
	aCapabilities.windowedModeSupported = false;
	aCapabilities.pausesOnFocusLost = true;
	aCapabilities.desktopOpenGLContext = false;
	aCapabilities.softwareFocusOverlay = true;
	return aCapabilities;
}

bool AndroidPlatformBackend::Init()
{
	if (gAndroidApp == nullptr)
		return false;
	mImpl->app = gAndroidApp;
	mImpl->app->userData = mImpl.get();
	mImpl->app->onAppCmd = &Impl::OnAppCmd;
	mImpl->app->onInputEvent = &Impl::OnInputEvent;
	mImpl->resumed = mImpl->app->activityState == APP_CMD_RESUME;
	gAndroidBackend = this;
	if (!RegisterAndroidJniMethods())
		LogInfoLn("Android: failed to register JNI input methods");
	return true;
}

void AndroidPlatformBackend::Shutdown()
{
	DestroyWindow();
	if (gAndroidBackend == this)
		gAndroidBackend = nullptr;
	if (mImpl != nullptr && mImpl->app != nullptr && mImpl->app->userData == mImpl.get())
		mImpl->app->userData = nullptr;
}

uint64_t AndroidPlatformBackend::GetTicksMs()
{
	timespec aTime{};
	clock_gettime(CLOCK_MONOTONIC, &aTime);
	return static_cast<uint64_t>(aTime.tv_sec) * 1000 + static_cast<uint64_t>(aTime.tv_nsec) / 1000000;
}

int64_t AndroidPlatformBackend::GetPerformanceCounter()
{
	timespec aTime{};
	clock_gettime(CLOCK_MONOTONIC, &aTime);
	return static_cast<int64_t>(aTime.tv_sec) * 1000000000 + aTime.tv_nsec;
}

int64_t AndroidPlatformBackend::GetPerformanceFrequency()
{
	return 1000000000;
}

void AndroidPlatformBackend::SleepMs(uint32_t theMilliseconds)
{
	if (theMilliseconds == 0)
		return;
	usleep(theMilliseconds * 1000);
}

bool AndroidPlatformBackend::CreateWindow(const PlatformWindowDesc&)
{
	if (mImpl->app == nullptr)
		return false;

	// The activity can deliver APP_CMD_INIT_WINDOW before the game asks for
	// its window. Pump the glue queue until that command has been processed.
	while (mImpl->window == nullptr && !mImpl->destroyed)
		mImpl->PumpEvents(50);

	if (mImpl->window == nullptr)
		return false;

	PlatformEvent anEvent;
	anEvent.type = PlatformEventType::WindowResized;
	anEvent.x = ANativeWindow_getWidth(mImpl->window);
	anEvent.y = ANativeWindow_getHeight(mImpl->window);
	mImpl->PushEvent(std::move(anEvent));
	return true;
}

void AndroidPlatformBackend::DestroyWindow()
{
	DestroyOpenGLContext();
	if (mImpl != nullptr)
	{
		mImpl->window = nullptr;
		mImpl->touchActive = false;
		mImpl->touchPointerId = -1;
	}
}

bool AndroidPlatformBackend::HasWindow() const
{
	return mImpl != nullptr && mImpl->window != nullptr;
}

void AndroidPlatformBackend::SetWindowTitle(const std::string&)
{
}

void AndroidPlatformBackend::SetWindowFullscreen(bool)
{
}

bool AndroidPlatformBackend::IsWindowFullscreen() const
{
	return true;
}

bool AndroidPlatformBackend::IsWindowFocused() const
{
	return mImpl != nullptr && mImpl->window != nullptr && mImpl->resumed && mImpl->focused;
}

void AndroidPlatformBackend::GetWindowSize(int& theWidth, int& theHeight)
{
	if (mImpl->window == nullptr)
	{
		theWidth = 0;
		theHeight = 0;
		return;
	}
	theWidth = ANativeWindow_getWidth(mImpl->window);
	theHeight = ANativeWindow_getHeight(mImpl->window);
}

void AndroidPlatformBackend::GetDrawableSize(int& theWidth, int& theHeight)
{
	GetWindowSize(theWidth, theHeight);
}

void* AndroidPlatformBackend::GetNativeWindowHandle()
{
	return mImpl->window;
}

bool AndroidPlatformBackend::PollEvent(PlatformEvent& theEvent)
{
	if (mImpl == nullptr || mImpl->app == nullptr)
		return false;
	mImpl->PumpEvents(0);
	{
		std::lock_guard aLock(mImpl->eventMutex);
		if (mImpl->events.empty())
			return false;
		theEvent = std::move(mImpl->events.front());
		mImpl->events.pop_front();
		return true;
	}
}

bool AndroidPlatformBackend::HasPendingEvents()
{
	if (mImpl == nullptr || mImpl->app == nullptr)
		return false;
	mImpl->PumpEvents(0);
	std::lock_guard aLock(mImpl->eventMutex);
	return !mImpl->events.empty();
}

uint32_t AndroidPlatformBackend::PollGamepads(GamepadState* theStates, uint32_t theCapacity)
{
	if (mImpl == nullptr || theStates == nullptr || theCapacity == 0 || !mImpl->resumed)
		return 0;

	std::vector<int32_t> aIds = GetAndroidGamepadDeviceIds();
	std::sort(aIds.begin(), aIds.end());
	aIds.erase(std::unique(aIds.begin(), aIds.end()), aIds.end());

	std::lock_guard aLock(mImpl->gamepadMutex);
	std::vector<AndroidGamepadInput> aNext;
	aNext.reserve(aIds.size());
	for (int32_t aDeviceId : aIds)
	{
		auto aIt = std::find_if(mImpl->gamepads.begin(), mImpl->gamepads.end(),
			[aDeviceId](const AndroidGamepadInput& theGamepad) { return theGamepad.deviceId == aDeviceId; });
		if (aIt != mImpl->gamepads.end())
			aNext.push_back(*aIt);
		else
		{
			AndroidGamepadInput aGamepad;
			aGamepad.deviceId = aDeviceId;
			aNext.push_back(aGamepad);
		}
	}
	mImpl->gamepads = std::move(aNext);

	const uint32_t aCount = std::min<uint32_t>(static_cast<uint32_t>(mImpl->gamepads.size()), theCapacity);
	for (uint32_t i = 0; i < aCount; ++i)
		theStates[i] = BuildAndroidGamepadState(mImpl->gamepads[i]);
	return aCount;
}

bool AndroidPlatformBackend::IsTextInputActive() const
{
	return mImpl != nullptr && mImpl->textInputActive;
}

void AndroidPlatformBackend::StartTextInput()
{
	mImpl->textInputActive = true;
	CallActivityStaticVoid("showSoftKeyboard");
}

void AndroidPlatformBackend::StopTextInput()
{
	mImpl->textInputActive = false;
	CallActivityStaticVoid("hideSoftKeyboard");
}

void AndroidPlatformBackend::SetTextInputArea(int, int, int, int)
{
}

void AndroidPlatformBackend::HandleAndroidTextInput(const std::string& theText)
{
	if (mImpl == nullptr || theText.empty())
		return;
	PlatformEvent anEvent;
	anEvent.type = PlatformEventType::TextInput;
	anEvent.text = theText;
	mImpl->PushEvent(std::move(anEvent));
}

void AndroidPlatformBackend::HandleAndroidKeyEvent(int32_t theKeyCode, int32_t theAction)
{
	if (mImpl == nullptr)
		return;
	const KeyCode aKey = AndroidKeyToKeyCode(theKeyCode);
	if (aKey == KEYCODE_UNKNOWN)
		return;
	PlatformEvent anEvent;
	anEvent.type = theAction == AKEY_EVENT_ACTION_UP ? PlatformEventType::KeyUp : PlatformEventType::KeyDown;
	anEvent.key = aKey;
	anEvent.nativeKey = static_cast<uint32_t>(theKeyCode);
	mImpl->PushEvent(std::move(anEvent));
}

void* AndroidPlatformBackend::CreateSystemCursor(int)
{
	return reinterpret_cast<void*>(static_cast<intptr_t>(1));
}

void* AndroidPlatformBackend::CreateCursorFromPixels(const uint32_t*, int, int)
{
	return reinterpret_cast<void*>(static_cast<intptr_t>(1));
}

void AndroidPlatformBackend::DestroyCursor(void*)
{
}

void AndroidPlatformBackend::SetCursor(void*)
{
}

void AndroidPlatformBackend::SetCursorVisible(bool)
{
}

void AndroidPlatformBackend::SetCursorPosition(int, int)
{
}

void AndroidPlatformBackend::SetClipboardText(const std::string& theText)
{
	if (gAndroidApp == nullptr || gAndroidApp->activity == nullptr || gAndroidApp->activity->vm == nullptr)
		return;
	ANativeActivity* aActivity = gAndroidApp->activity;
	bool aAttached = false;
	JNIEnv* aEnv = AttachCurrentJniEnv(aActivity->vm, aAttached);
	if (aEnv == nullptr)
		return;
	if (aActivity->clazz != nullptr)
	{
		jclass aClass = aEnv->GetObjectClass(aActivity->clazz);
		if (aClass != nullptr)
		{
			jmethodID aMethod = aEnv->GetStaticMethodID(aClass, "setClipboardText", "(Ljava/lang/String;)V");
			if (aMethod != nullptr)
			{
				jstring aString = Utf8ToJString(aEnv, theText);
				if (aString != nullptr)
				{
					aEnv->CallStaticVoidMethod(aClass, aMethod, aString);
					aEnv->DeleteLocalRef(aString);
				}
			}
			if (aEnv->ExceptionCheck())
				aEnv->ExceptionClear();
			aEnv->DeleteLocalRef(aClass);
		}
	}
	if (aAttached)
		aActivity->vm->DetachCurrentThread();
}

std::string AndroidPlatformBackend::GetClipboardText()
{
	if (gAndroidApp == nullptr || gAndroidApp->activity == nullptr || gAndroidApp->activity->vm == nullptr)
		return {};
	ANativeActivity* aActivity = gAndroidApp->activity;
	bool aAttached = false;
	JNIEnv* aEnv = AttachCurrentJniEnv(aActivity->vm, aAttached);
	if (aEnv == nullptr)
		return {};
	std::string aResult;
	if (aActivity->clazz != nullptr)
	{
		jclass aClass = aEnv->GetObjectClass(aActivity->clazz);
		if (aClass != nullptr)
		{
			jmethodID aMethod = aEnv->GetStaticMethodID(aClass, "getClipboardText", "()Ljava/lang/String;");
			if (aMethod != nullptr)
			{
				jstring aString = static_cast<jstring>(aEnv->CallStaticObjectMethod(aClass, aMethod));
				if (aString != nullptr)
				{
					aResult = JStringToUtf8(aEnv, aString);
					aEnv->DeleteLocalRef(aString);
				}
			}
			if (aEnv->ExceptionCheck())
				aEnv->ExceptionClear();
			aEnv->DeleteLocalRef(aClass);
		}
	}
	if (aAttached)
		aActivity->vm->DetachCurrentThread();
	return aResult;
}

void AndroidPlatformBackend::ShowMessageBox(const std::string& theTitle, const std::string& theText)
{
	__android_log_print(ANDROID_LOG_ERROR, "PvZPortable", "%s: %s", theTitle.c_str(), theText.c_str());
	if (gAndroidApp == nullptr || gAndroidApp->activity == nullptr || gAndroidApp->activity->vm == nullptr)
		return;
	ANativeActivity* aActivity = gAndroidApp->activity;
	bool aAttached = false;
	JNIEnv* aEnv = AttachCurrentJniEnv(aActivity->vm, aAttached);
	if (aEnv == nullptr)
		return;
	if (aActivity->clazz != nullptr)
	{
		jclass aClass = aEnv->GetObjectClass(aActivity->clazz);
		if (aClass != nullptr)
		{
			jmethodID aMethod = aEnv->GetStaticMethodID(aClass, "showMessageBox", "(Ljava/lang/String;Ljava/lang/String;)V");
			if (aMethod != nullptr)
			{
				jstring aTitle = Utf8ToJString(aEnv, theTitle);
				jstring aText = Utf8ToJString(aEnv, theText);
				if (aTitle != nullptr && aText != nullptr)
					aEnv->CallStaticVoidMethod(aClass, aMethod, aTitle, aText);
				if (aTitle != nullptr)
					aEnv->DeleteLocalRef(aTitle);
				if (aText != nullptr)
					aEnv->DeleteLocalRef(aText);
			}
			if (aEnv->ExceptionCheck())
				aEnv->ExceptionClear();
			aEnv->DeleteLocalRef(aClass);
		}
	}
	if (aAttached)
		aActivity->vm->DetachCurrentThread();
}

std::string AndroidPlatformBackend::GetBasePath()
{
	std::string aPath = mImpl->DataPath();
	if (!aPath.empty() && aPath.back() != '/')
		aPath.push_back('/');
	return aPath;
}

std::string AndroidPlatformBackend::GetPrefPath(const std::string&, const std::string&)
{
	return GetBasePath();
}

bool AndroidPlatformBackend::CreateOpenGLContext()
{
	if (mImpl->window == nullptr)
		return false;
	mImpl->glContextRequested = true;

	if (mImpl->context != EGL_NO_CONTEXT)
		return mImpl->CreateWindowSurface();

	mImpl->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (mImpl->display == EGL_NO_DISPLAY || !eglInitialize(mImpl->display, nullptr, nullptr))
	{
		mImpl->display = EGL_NO_DISPLAY;
		return false;
	}
	eglBindAPI(EGL_OPENGL_ES_API);

	const EGLint aConfigAttribs[] = {
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_RED_SIZE, 8,
		EGL_GREEN_SIZE, 8,
		EGL_BLUE_SIZE, 8,
		EGL_ALPHA_SIZE, 8,
		EGL_DEPTH_SIZE, 16,
		EGL_STENCIL_SIZE, 8,
		EGL_NONE,
	};
	EGLint aConfigCount = 0;
	if (!eglChooseConfig(mImpl->display, aConfigAttribs, &mImpl->config, 1, &aConfigCount) || aConfigCount == 0)
	{
		eglTerminate(mImpl->display);
		mImpl->display = EGL_NO_DISPLAY;
		return false;
	}

	const EGLint aContextAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	mImpl->context = eglCreateContext(mImpl->display, mImpl->config, EGL_NO_CONTEXT, aContextAttribs);
	if (mImpl->context == EGL_NO_CONTEXT)
	{
		eglTerminate(mImpl->display);
		mImpl->display = EGL_NO_DISPLAY;
		return false;
	}

	if (!mImpl->CreateWindowSurface())
	{
		eglDestroyContext(mImpl->display, mImpl->context);
		mImpl->context = EGL_NO_CONTEXT;
		eglTerminate(mImpl->display);
		mImpl->display = EGL_NO_DISPLAY;
		return false;
	}
	return true;
}

void AndroidPlatformBackend::DestroyOpenGLContext()
{
	if (mImpl == nullptr)
		return;
	if (mImpl->display != EGL_NO_DISPLAY)
	{
		eglMakeCurrent(mImpl->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		if (mImpl->surface != EGL_NO_SURFACE)
			eglDestroySurface(mImpl->display, mImpl->surface);
		if (mImpl->context != EGL_NO_CONTEXT)
			eglDestroyContext(mImpl->display, mImpl->context);
		eglTerminate(mImpl->display);
	}
	mImpl->surface = EGL_NO_SURFACE;
	mImpl->context = EGL_NO_CONTEXT;
	mImpl->display = EGL_NO_DISPLAY;
	mImpl->config = nullptr;
	mImpl->glContextRequested = false;
}

void AndroidPlatformBackend::SwapOpenGLBuffers()
{
	if (mImpl->display != EGL_NO_DISPLAY && mImpl->surface != EGL_NO_SURFACE)
		eglSwapBuffers(mImpl->display, mImpl->surface);
}

void* AndroidPlatformBackend::GetOpenGLProcAddress(const char* theName)
{
	if (theName == nullptr)
		return nullptr;
	void* aProc = reinterpret_cast<void*>(eglGetProcAddress(theName));
	if (aProc == nullptr)
		aProc = dlsym(RTLD_DEFAULT, theName);
	return aProc;
}

bool AndroidPlatformBackend::LoadVulkanLoader()
{
	if (mImpl->vulkanGetInstanceProcAddr != nullptr)
		return true;

	mImpl->vulkanHandle = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
	if (mImpl->vulkanHandle == nullptr)
		mImpl->vulkanHandle = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (mImpl->vulkanHandle == nullptr)
		return false;

	mImpl->vulkanGetInstanceProcAddr = dlsym(mImpl->vulkanHandle, "vkGetInstanceProcAddr");
	if (mImpl->vulkanGetInstanceProcAddr == nullptr)
	{
		dlclose(mImpl->vulkanHandle);
		mImpl->vulkanHandle = nullptr;
		return false;
	}
	return true;
}

void AndroidPlatformBackend::UnloadVulkanLoader()
{
	if (mImpl->vulkanHandle != nullptr)
		dlclose(mImpl->vulkanHandle);
	mImpl->vulkanHandle = nullptr;
	mImpl->vulkanGetInstanceProcAddr = nullptr;
}

void* AndroidPlatformBackend::GetVulkanGetInstanceProcAddr()
{
	return mImpl->vulkanGetInstanceProcAddr;
}

const char* const* AndroidPlatformBackend::GetVulkanInstanceExtensions(uint32_t* theCount)
{
	static const char* const aExtensions[] = {
		"VK_KHR_surface",
		"VK_KHR_android_surface",
	};
	if (theCount != nullptr)
		*theCount = 2;
	return aExtensions;
}

bool AndroidPlatformBackend::CreateVulkanSurface(void* theInstance, uint64_t& theSurface)
{
#ifdef PVZP_HAVE_VULKAN
	if (mImpl->window == nullptr || theInstance == nullptr || mImpl->vulkanGetInstanceProcAddr == nullptr)
		return false;

	const auto aGetProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(mImpl->vulkanGetInstanceProcAddr);
	const auto aCreateSurface = reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(
		aGetProcAddr(reinterpret_cast<VkInstance>(theInstance), "vkCreateAndroidSurfaceKHR"));
	if (aCreateSurface == nullptr)
		return false;

	VkAndroidSurfaceCreateInfoKHR aSurfaceInfo{};
	aSurfaceInfo.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
	aSurfaceInfo.window = mImpl->window;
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

void AndroidPlatformBackend::DestroyVulkanSurface(void* theInstance, uint64_t theSurface)
{
#ifdef PVZP_HAVE_VULKAN
	if (theInstance == nullptr || theSurface == 0 || mImpl->vulkanGetInstanceProcAddr == nullptr)
		return;
	const auto aGetProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(mImpl->vulkanGetInstanceProcAddr);
	const auto aDestroySurface = reinterpret_cast<PFN_vkDestroySurfaceKHR>(
		aGetProcAddr(reinterpret_cast<VkInstance>(theInstance), "vkDestroySurfaceKHR"));
	if (aDestroySurface != nullptr)
		aDestroySurface(reinterpret_cast<VkInstance>(theInstance),
			reinterpret_cast<VkSurfaceKHR>(static_cast<uintptr_t>(theSurface)), nullptr);
#else
	(void)theInstance;
	(void)theSurface;
#endif
}

SoundManager* AndroidPlatformBackend::CreateSoundManager()
{
	return CreateSoftwareSoundManager();
}

MusicInterface* AndroidPlatformBackend::CreateMusicInterface(SoundManager* theSoundManager)
{
	return CreateSoftwareMusicInterface(theSoundManager);
}

void AndroidPlatformBackend::SetAudioPaused(bool thePaused)
{
	mImpl->audioPaused = thePaused;
	SetSoftwareAudioPaused(mImpl->audioPaused || mImpl->backgroundPaused);
}

void NotifyAndroidGameReady()
{
	CallActivityStaticVoid("notifyGameReady");
}

} // namespace Sexy

namespace
{

std::string JStringToUtf8(JNIEnv* theEnv, jstring theText)
{
	if (theEnv == nullptr || theText == nullptr)
		return {};
	const jsize aLength = theEnv->GetStringLength(theText);
	const jchar* aChars = theEnv->GetStringChars(theText, nullptr);
	if (aChars == nullptr)
		return {};
	std::string aResult;
	for (jsize i = 0; i < aLength; ++i)
	{
		uint32_t aCodePoint = aChars[i];
		if (aCodePoint >= 0xD800 && aCodePoint <= 0xDBFF && i + 1 < aLength)
		{
			const uint32_t aLow = aChars[i + 1];
			if (aLow >= 0xDC00 && aLow <= 0xDFFF)
			{
				aCodePoint = 0x10000 + ((aCodePoint - 0xD800) << 10) + (aLow - 0xDC00);
				++i;
			}
		}
		AppendUtf8CodePoint(aResult, aCodePoint);
	}
	theEnv->ReleaseStringChars(theText, aChars);
	return aResult;
}

jstring Utf8ToJString(JNIEnv* theEnv, const std::string& theText)
{
	if (theEnv == nullptr)
		return nullptr;
	std::vector<jchar> aChars;
	aChars.reserve(theText.size());
	for (size_t i = 0; i < theText.size();)
	{
		const uint8_t aLead = static_cast<uint8_t>(theText[i]);
		uint32_t aCodePoint = 0;
		size_t aExtra = 0;
		if (aLead < 0x80)
		{
			aCodePoint = aLead;
		}
		else if ((aLead & 0xE0) == 0xC0)
		{
			aCodePoint = aLead & 0x1F;
			aExtra = 1;
		}
		else if ((aLead & 0xF0) == 0xE0)
		{
			aCodePoint = aLead & 0x0F;
			aExtra = 2;
		}
		else if ((aLead & 0xF8) == 0xF0)
		{
			aCodePoint = aLead & 0x07;
			aExtra = 3;
		}
		else
		{
			++i;
			continue;
		}
		if (i + aExtra >= theText.size())
			break;
		bool aValid = true;
		for (size_t j = 1; j <= aExtra; ++j)
		{
			const uint8_t aTrail = static_cast<uint8_t>(theText[i + j]);
			if ((aTrail & 0xC0) != 0x80)
			{
				aValid = false;
				break;
			}
			aCodePoint = (aCodePoint << 6) | (aTrail & 0x3F);
		}
		if (!aValid)
		{
			++i;
			continue;
		}
		i += aExtra + 1;
		if (aCodePoint <= 0xFFFF)
		{
			if (aCodePoint >= 0xD800 && aCodePoint <= 0xDFFF)
				aCodePoint = 0xFFFD;
			aChars.push_back(static_cast<jchar>(aCodePoint));
		}
		else if (aCodePoint <= 0x10FFFF)
		{
			aCodePoint -= 0x10000;
			aChars.push_back(static_cast<jchar>(0xD800 | (aCodePoint >> 10)));
			aChars.push_back(static_cast<jchar>(0xDC00 | (aCodePoint & 0x3FF)));
		}
		else
		{
			aChars.push_back(0xFFFD);
		}
	}
	return theEnv->NewString(aChars.data(), static_cast<jsize>(aChars.size()));
}

} // namespace

extern "C" JNIEXPORT void JNICALL
Java_io_github_wszqkzqk_pvzportable_PvZPortableActivity_nativeCommitText(JNIEnv* theEnv, jclass, jstring theText)
{
	if (gAndroidBackend == nullptr)
		return;
	gAndroidBackend->HandleAndroidTextInput(JStringToUtf8(theEnv, theText));
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_wszqkzqk_pvzportable_PvZPortableActivity_nativeKeyEvent(
	JNIEnv* theEnv, jclass, jint theKeyCode, jint theAction)
{
	(void)theEnv;
	if (gAndroidBackend != nullptr)
		gAndroidBackend->HandleAndroidKeyEvent(static_cast<int32_t>(theKeyCode), static_cast<int32_t>(theAction));
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_wszqkzqk_pvzportable_PvZPortableActivity_nativeDeleteBackward(
	JNIEnv* theEnv, jclass, jint theCount)
{
	(void)theEnv;
	if (gAndroidBackend == nullptr)
		return;
	for (jint i = 0; i < theCount; ++i)
	{
		gAndroidBackend->HandleAndroidKeyEvent(AKEYCODE_DEL, AKEY_EVENT_ACTION_DOWN);
		gAndroidBackend->HandleAndroidKeyEvent(AKEYCODE_DEL, AKEY_EVENT_ACTION_UP);
	}
}

namespace
{

bool RegisterAndroidJniMethods()
{
	if (gAndroidApp == nullptr || gAndroidApp->activity == nullptr || gAndroidApp->activity->clazz == nullptr)
		return false;
	ANativeActivity* aActivity = gAndroidApp->activity;
	JavaVM* aVm = aActivity->vm;
	if (aVm == nullptr)
		return false;

	JNIEnv* aEnv = nullptr;
	const jint aStatus = aVm->GetEnv(reinterpret_cast<void**>(&aEnv), JNI_VERSION_1_6);
	bool aAttached = false;
	if (aStatus == JNI_EDETACHED)
	{
		if (aVm->AttachCurrentThread(&aEnv, nullptr) != JNI_OK)
			return false;
		aAttached = true;
	}
	else if (aStatus != JNI_OK)
	{
		return false;
	}

	bool aRegistered = false;
	jclass aClass = aEnv->GetObjectClass(aActivity->clazz);
	if (aClass != nullptr)
	{
		JNINativeMethod aMethods[] = {
			{ "nativeCommitText", "(Ljava/lang/String;)V",
				reinterpret_cast<void*>(&Java_io_github_wszqkzqk_pvzportable_PvZPortableActivity_nativeCommitText) },
			{ "nativeKeyEvent", "(II)V",
				reinterpret_cast<void*>(&Java_io_github_wszqkzqk_pvzportable_PvZPortableActivity_nativeKeyEvent) },
			{ "nativeDeleteBackward", "(I)V",
				reinterpret_cast<void*>(&Java_io_github_wszqkzqk_pvzportable_PvZPortableActivity_nativeDeleteBackward) },
		};
		aRegistered = aEnv->RegisterNatives(aClass, aMethods,
			static_cast<jint>(sizeof(aMethods) / sizeof(aMethods[0]))) == JNI_OK;
		if (!aRegistered && aEnv->ExceptionCheck())
			aEnv->ExceptionClear();
		aEnv->DeleteLocalRef(aClass);
	}
	if (aAttached)
		aVm->DetachCurrentThread();
	return aRegistered;
}

} // namespace
