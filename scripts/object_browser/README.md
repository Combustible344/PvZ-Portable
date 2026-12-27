# Object Browser (Lua plugin)

A lazily expanded viewer with a quick-use Lua console for the reflection layer
(`pvz.reflect`).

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

## Quick-use console

- Class field rows have `get` / `set` buttons (the latter when writable);
  method signatures have `call` buttons. Clicking one fills the console with a
  snippet using `obj` as the receiver placeholder and type-based argument
  placeholders.
- Live-object rows use the real access path from `pvz.reflect.app()` or
  `pvz.reflect.board()`, including field/table indices.
- The console keeps its own persistent environment. `app`, `board`, `R`
  (`pvz.reflect`) and `obj` (defaults to `board`, or `app` without a board) are
  refreshed each run. Expressions are tried first (`return <input>`), then the
  input is executed as statements. Results and errors are shown newest-first.
- **Run** executes the text, **Copy** copies it to the system clipboard, and
  **Clear output** clears the result list. The host instruction budget still
  applies to console execution.

## Use

Copy this folder into the Lua scripts directory:

`%APPDATA%\io.github.wzsqkzqk\PvZPortable\scripts\object_browser\`

Open the game's **Lua VM Manager**, enable the Lua VM in the Options dialog and
select the **Object Browser** tab. The console executes only when **Run** is
pressed. The quick-use console needs host API v10.

The tree itself is read-only. It never calls `pvz.reflect.set()` or a game
method automatically. The console executes exactly the Lua you enter. Raw
field access in Lua is not read-only; see `docs/REFLECTION.md` for the
underlying API.

## Risk

Reflected handles point directly at live C++ objects. They have no ownership or
lifetime tracking. A pointer captured from `mPlants`, `mZombies`, a projectile
list, a screen or a dialog can become stale after the game frees that object.
Pause the game while inspecting, and avoid recursively expanding dynamic
collections during active combat unless you are prepared for the consequences.
Writing fields or calling methods can corrupt game state; the tree does not do
so, but snippets you run from the console can.
