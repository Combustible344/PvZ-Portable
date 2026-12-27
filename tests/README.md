# Lua and reflection tests

- **`lua/object_browser_smoke.lua`** — mock-based Lua smoke test for the Object Browser plugin. It mocks `imgui` and `pvz.reflect`, checks lazy metadata loading, field reading, cycle display and tree-stack balance. Run from the repository root with any Lua 5.4 interpreter:

  ```sh
  lua tests/lua/object_browser_smoke.lua
  ```

- **`lua/script_ui_smoke.lua`** — mock-based Lua smoke test for the migrated `on_imgui()` tabs of `scripts/autoplay` and `scripts/wisdom`. It checks text-input/password flags, checkbox and button handling, read-only log boxes, newest-first logs, and saved LLM config files. Run from the repository root:

  ```sh
  lua tests/lua/script_ui_smoke.lua
  ```

- **`reflection_smoke.cpp`** — development-only C++/Lua harness for the runtime reflection layer. It creates real `Sexy::Color` and `Sexy::Rect` values and verifies metadata lookup, field reads/writes, setters via both assignment and `pvz.reflect.set`, method calls, errors and supplemental value-type metadata, without opening a game window. It was linked against the normal project object files (excluding `src/main.cpp.obj` and the Windows resource object) and the vendored Lua 5.4 library; it is not part of the default CMake target.

- **`lua/reflection_smoke/`** — optional manual in-game smoke script. Copy the folder into an isolated `-savedir` under `scripts/`, start the game, and inspect `result.txt` next to the script. It waits for the drawn title screen, enters Adventure through reflected menu methods and checks live `LawnApp`, `Board` and `DataArray` access. Use a copied profile, not your real save directory.
