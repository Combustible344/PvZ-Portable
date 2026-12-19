# Native platform layer

The desktop platform layer no longer depends on SDL. It follows the same
boundary pattern as the rendering layer: the rest of the application calls a
small platform interface, and each supported OS provides an implementation.

## Boundaries

| Layer | Responsibility |
| :--- | :--- |
| `platform/PlatformBackend.h`, `platform/Platform.cpp` | Backend interface, `PlatformCapabilities` policy flags, debug-output hook and runtime selection. |
| `platform/Input.cpp` | Platform-neutral event dispatch, text input helpers, demo input recording, keyboard/mouse forwarding into `WidgetManager`. |
| `platform/Gamepad.h`, `platform/GamepadManager.cpp`, `platform/GamepadFocus.cpp` | Shared normalized gamepad state, connected-device snapshot/hotplug tracking, and gamepad focus navigation over focusable widgets. |
| `platform/Window.cpp` | Backend-neutral `SexyAppBase::MakeWindow` / fullscreen logic. |
| `platform/AudioOutputDevice.h` | PCM output sink contract used by the shared audio engine and implemented by `Win32Audio.cpp` / `AndroidAudio.cpp`. |
| `sound/` | Game-facing `SoundManager` / `MusicInterface` contracts, OpenMPT music, and the shared OS-agnostic `SoftwareAudio.cpp` engine (OGG/AU decoding and software mixer). |
| `platform/win32/` | Windows implementation: Win32 window + message pump, WGL OpenGL context, Vulkan loader/surface, cursor/clipboard/IME, timing, and WaveOut `AudioOutputDevice`. |
| `platform/android/` | Android NativeActivity/glue backend, EGL/Vulkan surface, touch/IME/keyboard, clipboard/dialogs, OpenSL ES `AudioOutputDevice`. |
| `graphics/RenderBootstrap.cpp` | Asks the active platform backend for a window/native graphics context, then initializes the selected `RenderBackend`. |

Platform-dependent policy in app/game code is expressed through
`PlatformCapabilities` (windowed-mode support, pause-on-focus-loss, and
desktop OpenGL context, plus whether a software focus overlay is needed)
instead of OS macros. Low-level filesystem path
handling stays in `FileSystem.cpp`, and renderer-specific platform details
(WGL/EGL, D3D11, Vulkan surface transforms) stay in their render backends.

The render backends only draw. They ask the platform for a window handle,
drawable size, GL entry points, or Vulkan surface; they never read input.

## Windows implementation

- **Window/events:** `Win32Platform.cpp` creates a Win32 window and translates
  `WM_*` messages into `PlatformEvent` values. The event stream covers window
  resize/focus/minimize, mouse motion/buttons/wheel, keyboard down/up and text
  input. A small message pump is stepped by `SexyAppBase::ProcessDeferredMessages`.
- **Keyboard/text:** Windows virtual keys map to the existing internal `KeyCode`
  enum. Text input enables IME composition and forwards UTF-16 characters as
  UTF-8 text.
- **Graphics integration:** WGL supplies OpenGL functions and buffer swaps;
  Vulkan is loaded dynamically from `vulkan-1.dll` and the surface is created
  with `VkWin32SurfaceCreateInfoKHR`; Direct3D 11 receives the platform HWND.
- **Audio:** `Win32Audio.cpp` implements only the WinMM `waveOut`
  `AudioOutputDevice`; the shared `sound/SoftwareAudio.cpp` provides
  the software mixer, `SoundManager`, `MusicInterface`, OGG (libvorbisfile)
  and AU decoding, and libopenmpt tracker playback. No SDL audio types remain.
- **System services:** timing (`GetTickCount`, QueryPerformanceCounter), cursor
  images, clipboard, message boxes, executable directory and `%APPDATA%` paths
  are provided by the Win32 backend.
- **Gamepad:** `Win32Gamepad.cpp` polls XInput slots 0–3 through
  `PlatformBackend::PollGamepads`; gamepad id is slot + 1. Buttons, sticks
  (cartesian +Y up), triggers and all four dpad directions are canonicalized in
  the shared `GamepadState`.

## Status

- Windows is implemented.
- Android has an initial arm64-v8a implementation in `platform/android/`. It
  runs as an `android.app.NativeActivity` through `android_native_app_glue`,
  supports Vulkan and EGL/OpenGL ES 2.0 (Vulkan is preferred when the NDK
  headers and the device loader are available), maps touch input to mouse
  events and uses `externalDataPath` for game resources. The Gradle app no
  longer downloads SDL or uses `SDLActivity`.
- Android audio uses OpenSL ES output (shared software mixer/decoders), and
  soft-keyboard text is forwarded through a hidden focused view and
  `InputConnection` to the game's normal `TextInput`/key event path.
- Android background/foreground transitions pause and resume all audio
  devices. When the native window is recreated, the Vulkan backend rebuilds
  its surface and swapchain; EGL output keeps its context and recreates only
  the window surface.
- Android clipboard access and message boxes use the Java framework through
  JNI (`ClipboardManager` and an `AlertDialog`).
- Android gamepad buttons/axes arrive through NativeActivity's input callback
  (`AInputEvent` gamepad/joystick sources) and are normalized into the same
  `GamepadState`. Connected gamepad ids are discovered through
  `InputManager.getInputDeviceIds()` so the backend also notices hotplug while
  idle; this is the only extra Java call and exists because NativeActivity has
  no input-device-added/removed callback.
- **Gamepad focus navigation:** `GamepadManager` keeps the per-frame snapshot
  and logs connections/disconnections. `GamepadFocus` walks the live widget
  tree every frame and collects controls that opt in through
  `Widget::IsFocusable()`; there is no hand-written per-screen control table.
  `ButtonWidget` subclasses opt in when visible, enabled, drawn and inside the
  viewport; `Checkbox` and `Slider` also opt in. Widgets below the active modal
  are skipped. The primary controller's dpad or left stick moves focus between
  the collected controls using their current absolute rectangles (350 ms
  initial repeat delay, then 120 ms). South/A activates the focused control:
  buttons reuse `ButtonPress` + `ButtonDepress`, checkboxes toggle and sliders
  adjust by 0.05 on left/right. East/B sends an Escape key event through the
  widget manager. The stick never moves the logical mouse pointer anymore.
  `GamepadFocus::DrawOverlay` draws the four embedded bracket-corner sprites
  (19×16 1x pixels each) around the focused control at its current size during
  `SexyAppBase::DrawDirtyStuff`; `PlatformCapabilities::softwareFocusOverlay`
  enables this on Windows and Android. Focus input is suspended and must
  return to neutral after background/focus transitions. The focused widget
  pointer is only compared by address when candidates are refreshed, and its
  last drawn rectangle is cached for safe overlay drawing.
- The previous SDL-based desktop, Emscripten and Nintendo Switch adapters were
  removed. CMake currently supports Windows and Android targets.
- Remaining gamepad work: action mapping configuration, per-player channels,
  input hints, remapping, vibration, motion and touchpad capabilities.
  `GamepadState` keeps normalized buttons/axes/triggers and per-device
  capability fields so those layers can be added without changing platform
  code.
