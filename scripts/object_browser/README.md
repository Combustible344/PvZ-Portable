# Object Browser (Lua plugin)

A read-only, lazily expanded viewer for the reflection layer (`pvz.reflect`).

## What it shows

- **Live objects**: opens `pvz.reflect.app()` and `pvz.reflect.board()` as live,
  non-owning handles. Expanding a field reads it at that moment; vector/array
  fields become numbered tables of live handles. Opening an object shows its
  public fields and the callable method signatures from its class and bases.
- **Classes**: lists every reflected class; expanding one loads its metadata
  only then, showing bases, public fields (type, writable flag) and callable
  method signatures.

The tree only evaluates children when the corresponding ImGui node is open.
`Fields`, `Methods`, class details and nested object fields are all lazy.

## Use

Copy this folder into the Lua scripts directory:

`%APPDATA%\io.github.wzsqkzqk\PvZPortable\scripts\object_browser\`

Open the game's **Lua VM Manager**, enable the Lua VM in the Options dialog and
select the **Object Browser** tab. The script only defines `on_imgui()`, so it
does not run any logic unless the tab is being drawn.

The viewer is read-only. It never calls `pvz.reflect.set()` or a game method.
Raw field access in Lua is not read-only, of course; see `docs/REFLECTION.md`
for the underlying API.

## Risk

Reflected handles point directly at live C++ objects. They have no ownership or
lifetime tracking. A pointer captured from `mPlants`, `mZombies`, a projectile
list, a screen or a dialog can become stale after the game frees that object.
Pause the game while inspecting, and avoid recursively expanding dynamic
collections during active combat unless you are prepared for the consequences.
Writing fields or calling methods can corrupt game state; the browser itself
does not do either.
