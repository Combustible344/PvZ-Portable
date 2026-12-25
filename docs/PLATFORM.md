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
| `Lawn/GamepadBoardCursor.cpp` | In-level gamepad control: a seed-slot cursor and a board-grid cursor, wired into the existing SeedPacket/Board planting and shovel paths. |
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
- **Gamepad action isolation layer:** `GamepadState` is only the normalized
  device snapshot owned by the platform backends and `GamepadManager`.
  `GamepadAction` (in `GamepadActions.h`) names logical controls: `Confirm`,
  `Cancel`, `ContextWest`, `ContextNorth`, `MenuStart`, `MenuBack`,
  `LeftShoulder`, `RightShoulder`, `LeftTrigger`, `RightTrigger`,
  `NavigateUp/Down/Left/Right` and `LeftStickClick`. `GamepadBindings` maps
  each action to one physical button or trigger (digital trigger threshold
  0.5); its default constructor restores the current South/East/West/North/
  Start/Back/LB/RB/LT/RT/D-pad/L3 layout. `GamepadManager::Update` resolves
  every connected `GamepadState` through the active `GamepadBindings` into a
  `GamepadInputState`; gameplay and UI consume `GetInputs()` / `GetPrimaryInput()`
  and the only query they need for buttons is `IsDown(GamepadAction)`, with
  normalized sticks read through `GetAxis(GamepadAxis)`.
  `GetStates()` / `GetPrimaryState()` remain the raw backend snapshot for
  diagnostics. A caller can clone the default `GamepadBindings`, change it
  with `BindButton()`, `BindTrigger()` or `Clear()` and call
  `GamepadManager::SetBindings()` to remap an action without changing any
  screen or cursor code. New controller models only need to normalize their
  hardware input into `GamepadState` (or replace the `PlatformBackend`);
  `GamepadFocus`, dialogs, menus and `GamepadBoardCursor` do not read raw
  `GamepadButton` indexes. Per-player binding profiles and persistence are
  not implemented yet, and analog stick axes are read as normalized axes
  rather than remapped button actions.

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
- On Android 13+, `PvZPortableActivity` intercepts the system splash exit and
  holds its `SplashScreenView` until `TitleScreen` is about to draw the first
  PopCap-logo frame; `PlatformNotifyGameReady()` calls the Java
  `notifyGameReady()` hook via JNI to release it. The activity uses the
  opaque black `PvZPortableTheme` (including the API 31+ splash background)
  so startup never exposes a transparent window or the launcher during loading.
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
- **In-level gamepad cursors:** when `LawnApp::IsGameplayGamepadInputActive()`
  is true (playing scene, no dialog/pause/cutscene), `GamepadFocus` hides the
  menu focus overlay (via `LawnApp::IsSceneGamepadFocusOverridden()`) and
  `GamepadBoardCursor` owns the controller. The left
  bumper / right bumper (and the LT/RT triggers as well, except in the Slot
  Machine and Zen Garden mini-games) moves the slot cursor through the live seed bank
  (wrapping, and skipping empty `SEED_NONE` placeholders on conveyor belts).
  In the Slot Machine mini-game the slot cursor instead selects only the
  usable seed-packet prizes the machine has spit out (like Raining Seeds),
  never the three reel cards; only the LT/RT triggers pull the lever. The
  dpad / left stick moves a separate lawn-grid cursor
  (clamped to the valid board). South / A picks the selected packet through
  `SeedPacket::MouseDown` and feeds the board-grid cell through
  `Board::MouseDownWithPlant`, keeping the seed held on invalid cells. On a
  ready Cob Cannon, South/A selects it through `Plant::MouseDown` and enters
  the `COBCANNON_TARGET` aim cursor; Dpad/stick moves the aim with the grid,
  South/A fires through `MouseDownCobcannonFire` after the same 30-tick
  guard as the mouse, and East/B cancels aiming. Moving the seed-slot cursor
  with LB/RB (or LT/RT) cancels the aim through
  `RefreshSeedPacketFromCursor` before changing slots, so a following South/A
  picks the selected seed instead of firing the Cob Cannon. The crosshair keeps the
  mouse cursor's visual anchor and follows the same 90 ms grid-slide
  animation as the gamepad bracket, so the two move together. For a seed or a
  pending Cob Cannon aim, the first East/B press mirrors the mouse cancel path
  through `RefreshSeedPacketFromCursor`, which returns bank/coin seeds and
  clears the other cursor states; that press is consumed without touching the
  shovel. With no selection, East/B is a hold-to-dig command only when the
  board actually exposes a usable shovel (`mShowShovel` and
  `CanInteractWithBoardButtons()`); modes without one leave B as a no-op
  instead of entering shovel-hold state. Holding it for about
  350 ms picks up the shovel and applies it to the current cell through the
  existing `PickUpTool` / `MouseDownWithTool` path exactly once; releasing
  earlier cancels. During the hold the bracket squeezes inward as a charge
  indicator and an animated `IMAGE_SHOVEL` icon at original size repeatedly
  thrusts forward and back along the 270-degree direction, with no scaling
  or sideways shake. The
  slot frame is drawn after game objects with the embedded 1x
  `slot_frame_p1_colored.png`; the board frame is stretched to the lawn cell
  (80x100, or 80x85 for pool/roof/garden cells) and carries the P1 letter,
  digit and pointer from the original player-cursor composite above the
  frame. The board P1 pointer continuously bobs up and down; the P1 badge
  added to the seed-slot frame is packed tightly against its pointer and
  shifted slightly down from top-edge-centred so the top seed bank keeps it
  on-screen (its pointer stays static). Only P1 has an in-level cursor. The
  logical mouse pointer is
  never moved or hidden. The board P1 cursor is also never hidden when the
  mouse is used; mouse movement/clicks remain live and own the normal
  preview/carried-seed positioning and take over input, while fresh gamepad
  input switches back. While gamepad mode is active, every collectible Coin
  drop (sun, money, seed packets, present awards, etc.) is auto-collected
  through `Coin::MouseDown`, except the falling seed packets in It's Raining
  Seeds, which are chosen by the player. The board cursor slides between
  cells (90 ms ease-out) and gives a short scale pulse after a successful
  planting. Input is
  re-armed only after neutral when returning from a
  dialog/pause, and automatic planting effects such as sun cost, cooldown,
  placement checks, sounds and tutorial progress remain owned by the
  original game logic. Start never opens the board menu in any mode: in Last
  Stand it presses the on-screen Start/Continue Onslaught button, and in other
  board modes it has no board action. When the board menu button is clickable,
  Back opens that Options dialog through the same `LawnApp::DoNewOptions` path
  used by Escape. In the
  Zen Garden game mode (including its Mushroom/Aquarium backdrops), X opens the
  Shop and Y moves to the next unlocked garden scene; X also opens the shop
  from Tree of Wisdom via its own `TreeOfWisdomOpenStore` entry, and Y wraps
  back to the main Garden. The in-level mini-games below override X for their
  own board actions, so X does not open any shop in those scenes.
  During level-intro Crazy Dave dialogue, South/A advances to the next line
  through the same `CutScene::AdvanceCrazyDaveDialog` path as Space/Return, so
  a dialogue that pauses the intro timer does not stall controller play.
- **Mini-game gamepad controls:** The board cursor special-cases the mini-games
  whose board uses non-standard input:
  - Dynamic seed banks (conveyor-belt levels and the Beghouled upgrade row)
    only expose packets that have actually appeared: LB/RB (or the triggers)
    wrap between occupied slots and skip `SEED_NONE` placeholders. The slot
    cursor also snaps to an occupied slot when packets shift on the belt or a
    packet is used.
  - In It's Raining Seeds the seed-bank cursor is reused for the usable
    seed-packet pickups that have appeared on the lawn: LB/RB cycles them
    (wrapping), the slot-frame/P1 cursor is drawn around the chosen packet, and
    South/A collects it through `Coin::MouseDown` before the normal
    `Board::MouseDownWithPlant` placement path. Those seed packets are no
    longer auto-collected in this mode, so the player chooses which falling
    card to pick up. When the selected coin disappears or is planted, the
    selection advances to the next available packet; switching the selection
    while a card is held puts it back through `RefreshSeedPacketFromCursor`.
  - In the Slot Machine mini-game only LT/RT pull the handle through
    `Challenge::SlotMachineTryPullLever`, the shared helper also used by the
    mouse handle click. It keeps the original 25-sun cost, idle-state guard,
    reel spin, lever animation, tutorial state and sounds. LB/RB do not pull
    the lever and never select the three reel cards. Instead they use the
    Raining Seeds pickup-selection mechanism: they wrap through the usable
    seed-packet pickups the machine has popped out, the slot-frame/P1 cursor
    is drawn around the selected pickup, and South/A collects it through
    `Coin::MouseDown` before the normal planting path. These popped packets
    are no longer auto-collected in this mode either.
  - In Beghouled, West/X on a planted cell selects that plant (lit with
    `Plant::mHighlighted`). While a plant is selected, each dpad/stick
    direction places the lawn cursor on that neighbouring cell around the
    selected plant, so the cursor represents the direction of the move; West/X
    there then swaps the two plants through the original `BeghouledDragStart`
    / `BeghouledDragUpdate` path. West/X again on the selected plant cancels
    the selection; West/X on a non-adjacent plant retargets the selection. In
    Beghouled Twist the board cursor moves freely over the whole 8x5 lawn.
    The rotating circular overlay's top-left anchor is the cursor cell clamped
    to the range where a 2x2 block fits (columns 0-6, rows 0-3), so on the
    last row or column the overlay still slides along that edge with the
    cursor. If the clamped 2x2 block is invalid (for example it contains a
    crater) the overlay hides, as with the mouse. It follows the mouse only
    while the mouse owns the pointer. West/X submits the overlay's current
    anchor to `BeghouledTwistMouseDown`.
    South/A is deliberately left as the seed-bank action in both Beghouled
    modes: LB/RB cycles the upgrade / Shuffle / Crater cards and South/A
    activates the selected card through `SeedPacket::MouseDown`.
  - In Whack a Zombie and Vasebreaker, West/X swings the hammer at the board
    cursor's cell. Whack a Zombie calls `Challenge::MouseDownWhackAZombie`
    (and its hammer reanimation is placed at the gamepad cell rather than the
    resting mouse; its animation also keeps updating when `mMouseIn` is false
    in touch/gamepad-only Android sessions); Vasebreaker calls
    `Challenge::ScaryPotterMalletPot` for
    the vase under the cursor. Whack a Zombie does not expose a shovel
    (`mShowShovel` is false), so after the common selection-cancellation branch
    B is a no-op and never enters the shovel-hold path or lets the hammer
    follow the last mouse position. South/A remains the seed-slot
    action. In Whack
    a Zombie that includes picking a seed-bank packet while the resting cursor
    is the hammer. Both modes hide the seed bank until some sun has been
    collected, and LB/RB do not select cards that are still off-screen. In
    Vasebreaker, once a vase releases a usable seed packet, LB/RB cycle those
    popped-out cards exactly like It's Raining Seeds (slot frame around the
    chosen packet, South/A collects it through `Coin::MouseDown`, and it is no
    longer auto-collected). When no such pickup is out, the visible bank card
    (Cherry Bomb) can be selected normally with South/A and LB/RB.
  - In Zombiquarium the board cursor leaves the lawn grid and follows the
    selected live zombie directly. Dpad/left stick picks the nearest zombie in
    that screen direction and the cursor bracket tracks the target. West/X
    drops a brain at the selected zombie through `ZombiquariumMouseDown`
    (using the zombie's brain-seeking anchor position). South/A remains the
    seed-bank action: LB/RB selects the Snorkel Zombie / Trophy card and
    South/A activates it through `SeedPacket::MouseDown` to place the zombie
    (or trophy). Sun and other ordinary coins remain auto-collected.
  - In Last Stand, Start presses the large Start/Continue Onslaught button
    while it is visible and enabled. This is the same state change as clicking its non-Widget
    `mStoreButton` (sets
    `STATECHALLENGE_LAST_STAND_ONSLAUGHT` and the 10-tick countdown).
  - While in-level Crazy Dave dialogue is showing (Vasebreaker's Adventure
    inter-stage talk and the Zen Garden tutorial), the board cursor is
    suspended and South/A advances the speech through
    `Challenge::AdvanceCrazyDaveDialog` / `ZenGarden::AdvanceCrazyDaveDialog`.
    This keeps the controller from getting stuck on the speech bubble.
- **Seed chooser gamepad cursor:** while `SeedChooserScreen` is shown,
  `LawnApp::IsSceneGamepadFocusOverridden()` hands the controller to
  `SeedChooserScreen::UpdateGamepad()` (generic UI focus remains active for
  modal dialogs over the chooser). Dpad/left stick moves a cursor over the
  8-column seed pool (repeat delay 350 ms, interval 120 ms), drawing the
  embedded `board_bracket_p1_colored.png` corner bracket around the focused
  pool card. South/A picks a pool card through `ClickedSeedInChooser`.
  Independently, LB/RB moves a cursor over the occupied slots in the seed
  bank (wrapping), drawing the full `slot_frame_p1_colored.png` frame plus
  the same down-shifted static P1 badge; East/B returns that bank-focused
  card through `ClickedSeedInBank`. Start activates
  Let's Rock only when all slots are full; X opens Shop, Y opens Almanac,
  left-stick click uses View Lawn on survival re-picks and Back opens Menu.
  The same D-pad/left-stick cursor can move down from the bottom
  seed row (or right from its last column) to the Imitater card when it is
  available. It uses the same seed-pool corner bracket; South/A opens
  `ImitaterDialog` for picking the copied seed, whose 8x5 grid uses the same
  stick/D-pad repeat, South/A to confirm and East/B or Back to cancel.
  The selected seed, bank index, sun/cooldown checks and sounds still come
  from the existing chooser state machine.
- **Almanac gamepad support:** while `AlmanacDialog` is the only dialog,
  `LawnApp::IsSceneGamepadFocusOverridden()` routes the controller to its own
  navigation. On the index page, D-pad/left stick cycles the View Plants,
  View Zombies and Close buttons and South/A activates the focused one. On
  the plant or zombie page, D-pad/left stick moves between available entries
  in that direction and immediately previews the focused entry; South/A has
  no extra action there. East/B or Back returns to the index, and from the
  index closes the Almanac. Focus uses the same four-corner `GamepadFocus`
  frame as other controller focus targets. Mouse operation remains available
  alongside.
- **Zen Garden gamepad cursor:** the board cursor follows the actual
  `GetSpecialGridPlacements()` entries (32 on the greenhouse grid, eight
  scattered spots in Mushroom/Aquarium), using their 80x85 bounds. D-pad/left
  stick picks the nearest placement in that on-screen direction, so the 8x4
  greenhouse arrangement works like a grid while the irregular layouts still
  land on the real pots. Tree of Wisdom instead uses one cursor covering a
  tighter small-tree rectangle; South/A feeds it tree food via `PickUpTool` /
  `MouseDownWithTool`, and Y wraps from Tree of Wisdom back to the main
  Garden. In Tree of Wisdom, either shoulder button (LB/RB or LT/RT) picks
  up the Tree Food from the single top slot so South/A can feed the tree.
  In the Zen Garden, LB/RB cycles the
  available garden tools (watering can, fertilizer, bug spray, phonograph,
  chocolate, glove, money sign, wheelbarrow); South/A applies the selected
  tool at the focused cell and South/A on a held glove plant moves it through
  `Board::MouseDownWithPlant`. In Garden (and Tree of Wisdom), the first
  East/B press clears a held tool/plant cursor; when no tool is held it opens
  the Options menu. Pickup and
  application go through `Board::PickUpTool` and
  `Board::MouseDownWithTool`, so item counts, tutorial progress and Garden
  behavior stay in the original logic. Because feeding tools select the
  plant via `Plant::mHighlighted`, the gamepad cursor clears and reapplies
  that flag for the plant in its focused Garden cell before applying a tool.
  In the Zen Garden the triggers instead give quick access to Stinky:
  LT wakes a sleeping Stinky through `ZenGarden::WakeStinky`, and RT feeds
  him one chocolate when one is in the player's inventory and he is not already
  high on chocolate (the same gating as the mouse). RT uses the same wake,
  particle, timer, inventory, foley and sample effects as clicking him with
  the chocolate tool. These
  triggers no longer cycle garden tools in the Zen Garden; LB/RB still do.
- **Store gamepad cursor:** while the Store dialog is the only dialog open,
  `LawnApp::IsSceneGamepadFocusOverridden()` routes input to
  `StoreScreen::UpdateGamepad()`, which spatially focuses both the eight shop
  spots and the enabled Back / Prev / Next controls. Dpad/left stick moves
  focus between them (350 ms repeat delay, then 120 ms). Focused items show
  the existing item highlight via `mMouseOverItem`; focused controls use
  their normal `mIsOver` hover visuals. A four-corner P1 focus frame is
  drawn around whichever target is focused. South/A activates the focused target
  (items take the same path as `StoreScreen::MouseDown`, including messages,
  sold-out/unavailable checks and `PurchaseItem`; controls use
  `ButtonDepress`). LB/RB switches store pages and East/B or Back exits the
  Store. Mouse movement keeps mouse-hover highlights in control, as on the
  board.
- The previous SDL-based desktop, Emscripten and Nintendo Switch adapters were
  removed. CMake currently supports Windows and Android targets.
- Remaining gamepad work: dedicated controllers for scenes that still hit-test
  custom regions or use non-Widget `GameButton`s (the challenge selection
  screen and any mini-games that remain mouse-driven, etc.); user-facing button
  remapping UI and persistence, per-player binding profiles and channels,
  stick-axis remapping/deadzones, input hints, vibration, motion and touchpad
  capabilities.
  `GamepadState` keeps normalized buttons/axes/triggers and per-device
  capability fields so those layers can be added without changing platform
  code.
