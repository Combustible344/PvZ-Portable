# Lua Scripts

The build includes Lua 5.4.7, a small script host that reads game state
directly, and a Dear ImGui 1.92.7-docking bridge for Lua-driven panels. There
is no exported plugin API or DLL loader. Game logic stays in C++; the Lua
layer only receives snapshots and calls existing game actions. The autoplay
bot is a Lua script, not a C++ game mode.

## Script location and lifecycle

The host creates this directory at startup and loads `autoplay.lua` from it:

- Windows: `%APPDATA%\io.github.wszqkzqk\PvZPortable\scripts\autoplay.lua`
- Android: `/sdcard/Android/data/io.github.wszqkzqk.pvzportable/files/scripts/autoplay.lua`

The host checks the file about every 500 ms and reloads it after its write time
or size changes. An error in a new script leaves the previous loaded script in
place; a runtime error stops the new script's tick callback until the next
file change. `on_load` and `on_unload` are optional; `on_tick(dt_ms)` is called
about every 100 ms while the game is running, including menus (the script can
check the scene). All callbacks run on the main thread and protected by
`pcall`. A per-callback instruction budget stops an accidental infinite loop.

On Android after the directory exists:

```powershell
adb push scripts/autoplay.lua /sdcard/Android/data/io.github.wszqkzqk.pvzportable/files/scripts/autoplay.lua
```

The main-menu Options dialog has a native **Lua VM (ImGui manager)**
checkbox. Unchecking it runs `on_unload`, closes the Lua state, stops
ticking/reload checks and clears all Lua-created ImGui windows. Checking it
again recreates the VM and reloads `autoplay.lua`. The switch is on by default
and lasts for the current run.

## `pvz` table

Indices are zero-based, matching the game's slot and grid indices.

- `pvz.app()`: `game_scene`, `game_mode`, `board_available`, `app_counter`
- `pvz.board()`: snapshot (`level`, `background`, `sun`, `current_wave`,
  `num_waves`, `total_spawned_waves`, `survival_stage`, `main_counter`,
  `update_counter`, `paused`, `level_complete`, counts)
- `pvz.player()`: profile snapshot
- `pvz.list_scripts()`: `.lua` files in the scripts directory with
  `name`, `size`, `active`, `has_tick`, `has_imgui`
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
- `pvz.reload()` → requests a reload after the current callback
- `pvz.log(...)`, `print(...)` → the game log prefixed with `[lua]`

`use_seed` goes through `SeedPacket::MouseDown` and
`Board::MouseDownWithPlant`: it respects sun, cooldowns, terrain, Lily Pad /
Flower Pot requirements and upgrade rules. It never spawns a plant directly.
`pvz.plants()`, `pvz.zombies()` and snapshots are copies; Lua never gets a raw
game pointer.

The script may `require` additional `.lua` modules from the same scripts
directory. Standard Lua libraries are available. Keep expensive work out of
`on_tick`; the host calls it at about 10 Hz and bulk per-object work belongs in
C++ or in occasional decisions.

## ImGui (`imgui` table)

The host owns the ImGui frame (`NewFrame`, `Render`, font texture and overlay
drawing). Do not call `imgui.NewFrame`, `imgui.EndFrame`, `imgui.Render`,
`imgui.GetDrawData` or `imgui.DestroyContext` from Lua; they are removed from
the table. The common
`ImGui::` functions and enum/flag constants are exposed as `imgui.*` and as
global constants (for example `ImGuiCond_FirstUseEver`). `ImDrawList*`
operations use the same names with the draw list as their first argument, and
`imgui.GetWindowDrawList()` returns a draw list handle. About 300 ImGui
functions are available. The binding was generated for the ImGui docking
branch; the host itself does not enable docking or multi-viewport mode.

An optional `on_imgui()` callback runs once per game frame, in every game
scene, even when `on_tick` is not due yet. Use it only to submit UI:

```lua
function on_imgui()
    if not state.show_ui then return end
    imgui.SetNextWindowPos(520, 20, ImGuiCond_FirstUseEver)
    local open, keep_open = imgui.Begin("My panel", state.show_ui)
    state.show_ui = keep_open
    if open then
        local changed, enabled = imgui.Checkbox("Enabled", state.enabled)
        if changed then state.enabled = enabled end
    end
    imgui.End() -- Call End even when Begin returned false.
end
```

Mouse/touch and wheel events are forwarded before the game's widget system.
While the pointer is over an ImGui window, the host sends `WantCaptureMouse`
to the game and blocks click-through. Keyboard and gamepad input are not
forwarded to ImGui in this version. ImGui's default font only contains Latin
glyphs; Chinese labels need a font added to the atlas.

The renderer uses the game's existing `Graphics::DrawTrianglesTex` path and
clips ImGui triangles against each draw command's clip rectangle, so the same
overlay works on all graphics backends without per-backend ImGui renderers.
No `imgui.ini` or ImGui log file is written; panel state lives in Lua.

The vendored sources are `third_party/imgui` (Dear ImGui 1.92.7-docking,
MIT) and `third_party/imgui_lua_bindings` (the generated gomgen bindings).

## First autoplay plugin

[`scripts/autoplay.lua`](../scripts/autoplay.lua) is a rule-based starter bot:

- collects sun/drops through the normal collectible path;
- builds a Sunflower economy on land rows;
- places shooters, Wall-nuts, Lily Pads and Flower Pots, preferring the least
  defended row;
- applies Twin Sunflower / Gatling Pea / Winter Melon / Gloom-shroom /
  Spikerock upgrades when those packets exist;
- uses Cherry Bomb, Jalapeno, Squash, Ice-shroom or Doom-shroom when danger is
  close;
- adds Pumpkins to established defenses.
- shows a small ImGui panel (`on_imgui`) with board status, an autoplay
  enable/disable checkbox and an option to open ImGui's built-in demo window.

It requires a manually chosen seed deck and starts acting only when
`SCENE_PLAYING` is active with no dialog. It deliberately does not drive the
seed chooser, menus or award screens in this first version: choose cards and
start the level as usual; the bot plays the board and stops on pause/award.
Full loop automation can be added through the same host later.

A practical pool-endless starter deck is Sunflower, Repeater, Gatling Pea,
Wall-nut, Lily Pad, Melon-pult, Winter Melon and Cherry Bomb. Add Flower Pot
for roof levels; Pumpkin, Squash, Jalapeno, Ice-shroom and Doom-shroom are
recognized if selected.
