# Lua Scripts

The build includes Lua 5.4.7 and a script host that reads game state directly.
There is no exported plugin API or DLL loader. Game logic stays in C++; the
Lua layer only receives snapshots and calls existing game actions. The
autoplay bot is a Lua script, not a C++ game mode.

## Script location and lifecycle

The host creates this directory at startup and scans its subfolders. Each
script lives in its own folder:

- Windows: `%APPDATA%\io.github.wszqkzqk\PvZPortable\scripts\autoplay\`
- Android: `/sdcard/Android/data/io.github.wszqkzqk.pvzportable/files/scripts/autoplay/`

A script folder needs `main.lua` and `script.json`. The manifest currently has
one field, the script's display name:

```json
{
    "name": "Autoplay"
}
```

The host rescans folders about every 500 ms, hot-reloads a script after its
`main.lua` changes, and loads each script in its own Lua state. A load/runtime
error is shown in that script's tab and stops its `on_tick` until the file
changes or all scripts are reloaded. `on_load` and `on_unload` are optional;
`on_tick(dt_ms)` is called about every 100 ms while the game is running,
including menus (the script can check the scene). All callbacks run on the
main thread and are protected by `pcall`. A per-callback instruction budget
stops an accidental infinite loop.

On Android after the directory exists:

```powershell
adb push scripts/autoplay /sdcard/Android/data/io.github.wszqkzqk.pvzportable/files/scripts/
```

The main-menu Options dialog has a native **Lua VM (ImGui)**
checkbox. Unchecking it runs `on_unload`, closes the Lua state, stops
ticking/reload checks and closes the Lua VM Manager window. Checking it again
recreates the VM and reloads every script. The switch is persisted in
`lua_vm.cfg` in the app-data folder (on by default when the file is absent).

## `pvz` table

Indices are zero-based, matching the game's slot and grid indices.

- `pvz.api_version`: host API version (`10`). Scripts should check this before
  relying on newer fields.
- `pvz.app()`: `phase` (`chooser`, `dialog`, `playing`, `ended`, or `other`),
  `game_scene`, `game_mode`, `board_available`, `choosing_seeds`,
  `dialog_count`, `app_counter`. `phase` and `dialog_count` are computed by
  the host; Lua scripts should not re-derive the phase from scene constants.
- `pvz.board()`: snapshot (`level`, `background`, `sun`, `current_wave`,
  `num_waves`, `total_spawned_waves`, `survival_stage`, `main_counter`,
  `update_counter`, `paused`, `level_complete`, counts)
- `pvz.player()`: profile snapshot
- `pvz.terrain()`: terrain type per row (`void`, `grass`, `dirt`, `pool`,
  `high`)
- `pvz.list_scripts()`: discovered script folders with `name`, `folder`, `size`,
  `active`, `has_tick`, `has_imgui`, `has_layout`, `error`
- `pvz.script_dir`: absolute directory of the running script
- `pvz.seed_packet_count()`, `pvz.seed_packet(slot)`: `slot`, `seed_type`,
  `imitater_type`, `cost`, `refresh_counter`, `refresh_time`, `active`,
  `can_pickup`
- `pvz.plants()`: array of `id`, `seed_type`, `imitater_type`, `col`, `row`,
  `x`, `y`, `health`, `max_health`, `state`, `state_countdown`
- `pvz.zombies()`: array of `id`, `zombie_type`, `row`, `x`, `y`,
  `body_health`, `helm_health`, `shield_health`, `phase`, `zombie_age`
- `pvz.can_plant(seed_type, col, row)` → `true` or `false, reason`
- `pvz.use_seed(slot, col, row)` → `true` or `false, reason`
- `pvz.collect_drops()` → `true` or `false, reason`
- `pvz.chooser()` → `need`, `chosen`, `busy`, `seeds` (`seed`, `selected`)
- `pvz.pick_seed(seed_type, selected)`, `pvz.start_level()`
- `pvz.shovel(col, row)`, `pvz.pause(paused)`
- `pvz.llm_start(url, api_key, body)` starts an asynchronous OpenAI-compatible
  chat-completions POST; `pvz.llm_busy()` reports whether one is in flight;
  `pvz.llm_poll()` returns `nil` or `{ ok, status, body, error }`.
- `pvz.reload()` → requests a reload after the current callback
- `pvz.log(...)`, `print(...)` → the game log prefixed with `[lua]`

### API v2 additions

- `pvz.board()` now also includes stage properties (`row_count`, `is_night`,
  `has_pool`, `has_fog`, `has_roof`, `has_gravestones`, `has_conveyor`,
  `has_progress_meter`, `is_final_survival_stage`, `final_boss_killed`,
  `award_spawned`), timers (`sun_countdown`, `suns_fallen`,
  `zombie_countdown`, `huge_wave_countdown`, `zombie_health_to_next_wave`),
  counts (`zombies_on_screen`, `gargantuar_count`, `untriggered_mowers`,
  `survival_flags_completed`, `coins_collected`, `level_coins_collected`,
  `plants_eaten`, `plants_shoveled`, `graves_cleared`), and `challenge` state
  (`state`, `state_counter`, `survival_stage`, `conveyor_belt_counter`,
  `score`, `grid_x`, `grid_y`, `scary_potter_pots`, `rain_counter`).
- `pvz.player()` adds `name`, `id`, play time and new/unlock flags.
- `pvz.plants()` adds attack/target/cooldown fields and boolean states
  (`subclass`, `target_x`, `target_y`, `start_row`, `launch_counter`,
  `launch_rate`, `shooting_counter`, `disappear_countdown`,
  `do_special_countdown`, `blink_countdown`, `recently_eaten_countdown`,
  `wake_up_counter`, `target_zombie_id`, `on_bungee_state`, `asleep`,
  `on_board`, `squished`).
- `pvz.zombies()` adds maximum health, helmets/shields, speed/altitude,
  wave, status counters and flags (`body_max_health`, `helm_health_max`,
  `shield_health_max`, `helm_type`, `shield_type`, `flying_health`,
  `flying_max_health`, `from_wave`, `phase_counter`, `zombie_height`,
  `chilled_counter`, `buttered_counter`, `ice_trap_counter`,
  `target_plant_id`, `target_row`, `target_col`, `use_ladder_col`,
  `is_eating`, `has_head`, `has_arm`, `has_object`, `in_pool`,
  `on_high_ground`, `mind_controlled`, `vel_x`, `altitude`, `scale`).
- `pvz.grid_items()`: graves, craters, ladders, brains, portals and other
  board grid items.
- `pvz.lawn_mowers()`, `pvz.projectiles()`, `pvz.coins()`: read-only
  snapshots with type, state, position, counters and target/health fields.
- `pvz.dialogs()`: current dialogs with `index`, `id`, `button_mode`,
  `result`, `is_modal`, `header`, `lines`, `footer`, and visible `buttons`
  (`id`, `label`).
- `pvz.press_dialog_button(index, button_id?)`: safely presses only a visible
  Yes/No button on the indexed dialog. Omitting `button_id` presses Yes.

### Lua HTTP API (API v3)

`pvz.http_start(method, url, body?, headers?)` starts one asynchronous HTTP(S)
request and returns `true`, or `false, error`. Methods: GET, POST, PUT, PATCH,
DELETE, HEAD. `body` is optional (default empty). `headers` is an optional
table mapping header names to string values, e.g. Authorization or Accept.
Host, Content-Length, Transfer-Encoding and Connection are managed by the
client and rejected from the table. If a nonempty body has no Content-Type,
the host adds `application/json`.

```lua
local ok, err = pvz.http_start("GET", "https://example.com/data.json")
-- Later in on_tick:
local r = pvz.http_poll()
if r then
    -- r = { ok, status, body, error, content_type }
end
pvz.http_busy()

pvz.http_start("POST", "https://example.com/hook", '{"x":1}',
    { ["Authorization"] = "Bearer TOKEN" })
```

`pvz.http_busy()` returns whether the single Lua HTTP slot is in flight.
`pvz.http_poll()` returns nil until a result is ready, then exactly one table
with `ok` (2xx), `status`, `body`, `error`, `content_type`; the result is
removed after polling. Non-2xx responses still return their status and body
with `ok=false`; `error` is reserved for transport failures. The request runs
on a worker thread with a 20 s total timeout and uses the same libcurl +
mbedTLS + bundled Mozilla CA bundle as the LLM client. Only http:// and
https:// URLs are accepted; redirects stop after 5 hops. Request body limit
is 1 MiB and response body limit is 4 MiB. The Lua HTTP slot is independent
from the LLM request slot, so both may be in flight at once.

### Game event queue (API v7)

Game code queues named events; `PvzpLuaScriptHost::Tick()` drains the queue at a
safe point on the main thread and dispatches to subscribed Lua closures.
`pvz.on(name, callback)` registers a callback and returns an integer token.
`pvz.off(token)` unregisters it. Subscriptions are automatically removed when
the script is reloaded, unloaded, disabled or closed. Handlers receive one
table: `{ event = name, a = integer, b = integer, c = integer, d = integer }`.
Callbacks run on the main thread; keep them short. A handler error marks that
script as errored, just like an `on_tick` error. New subscriptions made inside
a handler apply to future events. The queue holds up to 1024 events and each
tick dispatches at most 1024 (to cap feedback loops).

```lua
local token = pvz.on("plant_added", function(e)
    pvz.log(string.format("plant type=%d at %d,%d id=%d", e.a, e.b, e.c, e.d))
end)
-- later
pvz.off(token)
```

Current event types and their integer fields:

| event | a | b | c | d |
| --- | --- | --- | --- | --- |
| `tree_wisdom_speech` | talk index | tree size | source: 0=babble, 1=post-feed wisdom, 2=repeat | - |
| `level_start` | level | game mode | - | - |
| `wave_start` | current wave index | num waves | - | - |
| `plant_added` | seed type | col | row | plant id |
| `zombie_spawned` | zombie type | row | from wave | zombie id |
| `pause_changed` | paused (1/0) | - | - | - |
| `dialog_opened` | dialog id | is modal (1/0) | - | - |
| `dialog_closed` | dialog id | - | - | - |

### Tree of Wisdom API (API v8)

`pvz.board().challenge` additionally exposes `tree_mode`, `tree_speaking`,
`tree_talk_index`, and `tree_size`. `pvz.set_tree_wisdom_text(text)` sets a
temporary replacement for the Tree of Wisdom speech-bubble text; `nil` clears
it and restores the original `[TREE_OF_WISDOM_n]` string. The override field
is never persisted in saves. `pvz.set_tree_wisdom_hold(true|false)` pauses or
resumes the Tree of Wisdom speech countdown.

The host queues `tree_wisdom_speech` directly from `TreeOfWisdomBabble`,
`TreeOfWisdomGiveWisdom`, and `TreeOfWisdomSayRepeat`, so scripts subscribe to
the same generic event bus as every other event; no `on_tick` state comparison
is needed for triggering. [`scripts/wisdom`](../scripts/wisdom/main.lua) uses
`pvz.on("tree_wisdom_speech", ...)`: it reacts only to `source == 1`
(`TreeOfWisdomGiveWisdom`, the post-feeding wisdom), so one feeding triggers
exactly one request for one original English aphorism through
`pvz.http_start`; autonomous babble and repeat use vanilla text. While waiting, the
bubble shows `...` and its countdown is held; on the response the script sets
the generated text, releases the hold, and restores the vanilla text when the
speech ends, the script is disabled, or the script is unloaded. There is no
background prefetch or quote cache. See [WISDOM.md](WISDOM.md) for details.

### Reflection and custom ImGui (API v9)

`pvz.reflect` exposes live, non-owning handles to C++ game objects, with
generated metadata for public data fields and callable public methods:

```lua
local app = pvz.reflect.app()
local board = app.mBoard                 -- live Board handle
pvz.log(board.mSunMoney)                 -- read a public field
board.mSunMoney = 500                    -- write a writable public field
local plants = board.mPlants             -- snapshot table of live Plant handles
if plants[1] then
    pvz.log(plants[1].mPlantCol, plants[1].mPlantHealth)
end
pvz.log(board:CountZombiesOnScreen())    -- call a public method with ':'
```

Entry points: `app()`, `board()`, `class_names()`, `class_info(name)`,
`class_of(obj)`, `address(obj)`, `is_instance(obj, name)`, `cast(obj, name)`,
`get(obj, field)`, `set(obj, field, value)`, and the unsafe `from_address`.
Object handles support `obj.field`, `obj.field = value`, `obj:Method(args)`,
`obj.__class` and `obj.__address`. The generated metadata currently covers
game, related UI and value classes; `DataArray<T>`, `std::vector<T>` and
`std::array<T, N>` fields appear as Lua arrays of live handles. See
[REFLECTION.md](REFLECTION.md) for the generation scope, supported signatures,
limits and safety warnings.

A script may define `on_imgui()` to draw its own tab with the vendored ImGui
bindings. When present it replaces `ui_layout()` for that script. The host
owns the frame/window; call `imgui.*` only inside the callback and balance
`TreePop()` / `EndChild()`. The bundled `scripts/object_browser` plugin uses
`pvz.reflect` and `on_imgui()` to show a lazy live-object and class-method
browser.

### ImGui text input helpers (API v10)

For `on_imgui()` tabs the host exposes two helpers that wrap Dear ImGui text
editing while keeping the value in Lua:

```lua
local newText, changed = pvz.ui_input_text(label, value, width)
local newText2, changed2 = pvz.ui_input_text_multiline(label, value, width, height)
```

`value` may be nil/empty. The functions draw the widget and return the updated
string plus a boolean `changed`; the caller stores the returned string for the
next frame. `label` is both ImGui's ID and (unless it starts with `##`) its
visible label. `width <= 0` uses the default item width (multiline: available
width); multiline `height <= 0` uses 80 px. Buffers are limited to 1 MiB. Call
these only while an `on_imgui()` frame is being rendered; they must not be
called from `on_tick`.

`use_seed` goes through `SeedPacket::MouseDown` and
`Board::MouseDownWithPlant`: it respects sun, cooldowns, terrain, Lily Pad /
Flower Pot requirements and upgrade rules. It never spawns a plant directly.
`pvz.plants()`, `pvz.zombies()` and the legacy snapshot getters are copies.
The separate `pvz.reflect` API does expose non-owning raw-object handles; see
its safety notes below and in [REFLECTION.md](REFLECTION.md).

The script may `require` additional `.lua` modules from its own script folder.
Standard Lua libraries are available. Keep expensive work out of `on_tick`;
the host calls it at about 10 Hz and bulk per-object work belongs in C++ or in
occasional decisions.

## Script UI layout

The host draws one **Lua VM Manager** window. The `main` tab is the management
page and contains the `Unload all scripts` and `Reload all scripts` buttons.
Every loaded script gets its own tab, named from `script.json`.

If a script defines an `on_imgui()` global, the host calls it while that tab
is visible instead of reading `ui_layout()`. This gives the script direct
access to the `imgui` bindings for custom widgets such as lazy trees. The host
already owns the ImGui frame and `Lua VM Manager` window; `NewFrame`,
`EndFrame`, `Render`, `GetDrawData` and `DestroyContext` are removed from the
script-visible `imgui` table.

A script supplies its tab's control layout by defining `ui_layout()` and
returning an array of control tables. The host reads this table while the
tab is visible and creates the widgets itself:

```lua
function ui_layout()
    return {
        { type = "text", text = "Hello from this script" },
        { type = "separator" },
        { type = "checkbox", id = "enabled", label = "Enabled", value = state.enabled },
        { type = "button", id = "reset", label = "Reset" },
    }
end

function on_ui_event(id, value)
    if id == "enabled" then
        state.enabled = value
    elseif id == "reset" then
        state.enabled = true
    end
end
```

Supported control types are `text` (`text`), `separator`, `checkbox` (`id`,
`label`, `value`), `button` (`id`, `label`) and `input` (`id`, `label`,
`value`, optional `password = true`). A changed checkbox calls
`on_ui_event(id, value)`; a pressed button calls `on_ui_event(id)`; an edited
input calls `on_ui_event(id, text)`. The layout is rebuilt while its tab is
visible, so return values that reflect current state.
The `log` control (`id`, `lines`, optional `height`) renders a read-only
multiline input box, so the text can be selected with the mouse and copied
with Ctrl+A / Ctrl+C. Lines are displayed newest-first. Without a positive
`height`, the box consumes the remaining height of the manager window.

The manager is drawn with Dear ImGui 1.92.7-docking using the game's existing
`Graphics::DrawTrianglesTex` path. Mouse/touch and wheel events are forwarded
before the game's widget system; while the pointer is over the manager, game
clicks behind it are blocked. Keyboard text input (plus basic editing keys)
is forwarded while an `input` control has focus; gamepad input is not.
ImGui's default font only contains Latin glyphs;
Chinese labels need a font added to the atlas. No `imgui.ini` or ImGui log file
is written.

The vendored sources are `third_party/imgui` (Dear ImGui 1.92.7-docking,
MIT) and `third_party/imgui_lua_bindings` (the generated gomgen bindings).

## Autoplay script

[`scripts/autoplay/main.lua`](../scripts/autoplay/main.lua) uses the host only
as a stable state/action bridge. All decisions come from a cloud LLM over the
OpenAI-compatible Chat Completions API. When `Autoplay enabled` is checked:

- it collects sun/drops automatically;
- in `chooser` it lets the model pick/unpick seeds and start only after all
  card slots are chosen;
- in `playing` it lets the model plant, shovel, pause/resume, or wait;
- it sends the compact state snapshot plus the last action result (`R|...`)
  to the model at a throttled rate (one request in flight);
- it parses the model's single JSON action, validates and executes it, and
  returns the result on the next turn;
- requests pause while phase is `dialog` or `other`, and the start transition
  is guarded against duplicate calls.

The tab contains Base URL, Model, API key, the enable checkbox, status text,
and the copyable concise log (`PHASE`, `REQ`, `OK`, `FAIL`, `SKIP`).
The log area has a `Show raw content` checkbox that switches the copyable box to the latest raw LLM request/response bodies, and a `Clear logs` button that clears both concise and raw logs.  The LLM
config is stored next to the script in `llm_config.txt`; it is read with
whitespace trimmed so CRLF copied between Windows and Android is harmless.

Keep the host contract stable: changing only `scripts/autoplay/main.lua` and
copying it to the script folder hot-reloads in about 500 ms, with no rebuild.
Only adding new native capabilities to `pvz.*` requires rebuilding the host.
