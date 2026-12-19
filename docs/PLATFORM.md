# Native platform layer

The desktop platform layer no longer depends on SDL. It follows the same
boundary pattern as the rendering layer: the rest of the application calls a
small platform interface, and each supported OS provides an implementation.

## Boundaries

| Layer | Responsibility |
| :--- | :--- |
| `platform/PlatformBackend.h`, `platform/Platform.cpp` | Backend interface, `PlatformCapabilities` policy flags, debug-output hook and runtime selection. |
| `platform/Input.cpp` | Platform-neutral event dispatch, text input helpers, demo input recording, keyboard/mouse forwarding into `WidgetManager`. |
| `platform/Window.cpp` | Backend-neutral `SexyAppBase::MakeWindow` / fullscreen logic. |
| `platform/audio/` | `AudioOutputDevice` PCM interface, shared OGG/AU decoding, OpenMPT music, software mixer, `SoundManager` and `MusicInterface`. No OS headers. |
| `platform/win32/` | Windows implementation: Win32 window + message pump, WGL OpenGL context, Vulkan loader/surface, cursor/clipboard/IME, timing, and WaveOut `AudioOutputDevice`. |
| `platform/android/` | Android NativeActivity/glue backend, EGL/Vulkan surface, touch/IME/keyboard, clipboard/dialogs, OpenSL ES `AudioOutputDevice`. |
| `graphics/RenderBootstrap.cpp` | Asks the active platform backend for a window/native graphics context, then initializes the selected `RenderBackend`. |

Platform-dependent policy in app/game code is expressed through
`PlatformCapabilities` (windowed-mode support, pause-on-focus-loss, and
desktop OpenGL context) instead of OS macros. Low-level filesystem path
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
  `AudioOutputDevice`; the shared `platform/audio/SoftwareAudio.cpp` provides
  the software mixer, `SoundManager`, `MusicInterface`, OGG (libvorbisfile)
  and AU decoding, and libopenmpt tracker playback. No SDL audio types remain.
- **System services:** timing (`GetTickCount`, QueryPerformanceCounter), cursor
  images, clipboard, message boxes, executable directory and `%APPDATA%` paths
  are provided by the Win32 backend.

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
- The previous SDL-based desktop, Emscripten and Nintendo Switch adapters were
  removed. CMake currently supports Windows and Android targets.
- Gamepad UI navigation is not part of this refactor; Windows gamepad support
  can be added later as an XInput-backed input source feeding the same widget
  manager.
