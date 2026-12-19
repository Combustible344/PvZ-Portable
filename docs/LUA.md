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

- `pvz.app()`: `game_scene`, `game_mode`, `board_available`, `app_counter`
- `pvz.board()`: snapshot (`level`, `background`, `sun`, `current_wave`,
  `num_waves`, `total_spawned_waves`, `survival_stage`, `main_counter`,
  `update_counter`, `paused`, `level_complete`, counts)
- `pvz.player()`: profile snapshot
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
- `pvz.reload()` → requests a reload after the current callback
- `pvz.log(...)`, `print(...)` → the game log prefixed with `[lua]`

`use_seed` goes through `SeedPacket::MouseDown` and
`Board::MouseDownWithPlant`: it respects sun, cooldowns, terrain, Lily Pad /
Flower Pot requirements and upgrade rules. It never spawns a plant directly.
`pvz.plants()`, `pvz.zombies()` and snapshots are copies; Lua never gets a raw
game pointer.

The script may `require` additional `.lua` modules from its own script folder.
Standard Lua libraries are available. Keep expensive work out of `on_tick`;
the host calls it at about 10 Hz and bulk per-object work belongs in C++ or in
occasional decisions.

## Script UI layout

The host draws one **Lua VM Manager** window. The `main` tab is the management
page and contains the `Unload all scripts` and `Reload all scripts` buttons.
Every loaded script gets its own tab, named from `script.json`.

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
The `log` control (`id`, `lines`, optional `height`) renders a scrollable
child window that follows the newest line.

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

## First autoplay plugin

[`scripts/autoplay/main.lua`](../scripts/autoplay/main.lua) is a rule-based starter bot:

- collects sun/drops through the normal collectible path;
- builds a Sunflower economy on land rows;
- places shooters, Wall-nuts, Lily Pads and Flower Pots, preferring the least
  defended row;
- applies Twin Sunflower / Gatling Pea / Winter Melon / Gloom-shroom /
  Spikerock upgrades when those packets exist;
- uses Cherry Bomb, Jalapeno, Squash, Ice-shroom or Doom-shroom when danger is
  close;
- adds Pumpkins to established defenses.
- supplies its tab's control layout through `ui_layout()`: board status and an
  autoplay enable/disable checkbox, handled by `on_ui_event()`.

It requires a manually chosen seed deck and starts acting only when
`SCENE_PLAYING` is active with no dialog. It deliberately does not drive the
seed chooser, menus or award screens in this first version: choose cards and
start the level as usual; the bot plays the board and stops on pause/award.
Full loop automation can be added through the same host later.

A practical pool-endless starter deck is Sunflower, Repeater, Gatling Pea,
Wall-nut, Lily Pad, Melon-pult, Winter Melon and Cherry Bomb. Add Flower Pot
for roof levels; Pumpkin, Squash, Jalapeno, Ice-shroom and Doom-shroom are
recognized if selected.
