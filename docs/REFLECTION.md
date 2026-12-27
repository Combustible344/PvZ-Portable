# Lua 反射层与 Object Browser

> 当前宿主 API 版本：`10`  
> 生成数据：131 个类、1453 个公开字段、1772 个可调用公开方法（由 `tools/gen_lua_reflection.py` 生成，当前源码快照）

这一层不是“给每个能力手写一个 `pvz.xxx` 包装”，而是把游戏对象本身交给 Lua：

- `pvz.reflect` 返回**实时对象的非拥有句柄**，可以直接读字段、写字段、调用公开方法。
- 类的字段/方法表来自 libclang 解析全部游戏与相关 UI 头文件后的**一次性生成元数据**；新增业务逻辑通常只改 Lua。
- `on_imgui()` 让插件直接在 Lua VM Manager 的脚本页内用 Dear ImGui 绘制任意界面；`scripts/object_browser` 是配套的懒加载对象浏览器。

## Lua API

### 根对象与元数据

| API | 说明 |
|---|---|
| `pvz.reflect.app()` | 返回 `LawnApp*`（`gLawnApp`）的实时句柄；尚未创建时为 `nil` |
| `pvz.reflect.board()` | `pvz.reflect.app().mBoard` 的快捷入口；没有棋盘时为 `nil` |
| `pvz.reflect.class_names()` | 返回全部已反射类的名称数组 |
| `pvz.reflect.class_info(name)` | 返回 `{ name, bases, fields, methods, field_count, method_count }`；不存在时返回 `nil` |
| `pvz.reflect.class_of(obj)` | 返回句柄的类名 |
| `pvz.reflect.address(obj)` | 返回句柄的 C++ 地址（仅用于调试/标识，不是稳定 ID） |
| `pvz.reflect.is_instance(obj, name)` | `obj` 是否就是 `name` 或它的公开派生类 |
| `pvz.reflect.cast(obj, name)` | 向公开基类转换；成功返回新句柄，失败返回 `nil, error` |
| `pvz.reflect.get(obj, field)` | 按字段名读取；失败返回 `nil, error` |
| `pvz.reflect.set(obj, field, value)` | 按字段名写入；成功返回 `true`，不合法时抛出 Lua 错误 |
| `pvz.reflect.from_address(address, name)` | **危险入口**：把任意非空地址包装成指定类的句柄，不校验地址有效性 |

`class_info().fields` 是**展平后的可访问字段**（包含公开继承字段），每项：

```lua
{ name = "mSunMoney", type = "int32_t", owner = "Board", writable = true }
```

`class_info().methods` 按方法名合并重载，每项：

```lua
{
    name = "MouseDown",
    owner = "Board",
    signatures = "void MouseDown(int, int, int)\nvoid MouseDown(int, int, int, ... )",
}
```

`bases` 只列直接公开基类；`fields` / `methods` 已按 C++ 名字隐藏规则展平（派生类成员遮住同名基类成员）。

### 对象句柄

对反射句柄 `obj`：

```lua
obj.mSunMoney              -- 读取公开字段
obj.mSunMoney = 500        -- 写入公开且可写的字段
obj:CountZombiesOnScreen() -- 调用公开方法（必须用冒号传 self）
obj.GetRed                 -- 返回方法函数；直接 dot 调用不会自动带 self
obj.__class                -- 类名字符串
obj.__address              -- 整数地址
```

- 方法重载由生成的 dispatcher 按参数个数/类型选择；未匹配时抛出 Lua 错误。
- `obj.mPlants`、`obj.mZombies` 等 `DataArray<T>` 字段返回 **Lua 数组快照**，元素是指向原对象的实时句柄；`std::vector` / `std::array` 同理。读取数组本身是快照，改写数组元素对象的字段仍作用于原对象。
- `std::unique_ptr<T>`、`std::shared_ptr<T>` 返回指向持有对象的句柄。
- 未反射或不支持的值类型读取为 `nil`；字段表中仍能看到它的 C++ 类型名。
- 枚举/布尔/数值/`std::string`/`std::string_view`/C 字符串在 Lua 中直接是整数、布尔、数值或字符串。

### 当前生成范围与边界

当前生成器覆盖：

- `src/Lawn/**`、`LawnApp.h` 的玩法、实体与 UI 类；
- `SexyAppFramework` 的 `widget/`、`misc/`、`graphics/` 类，以及 `SexyApp`/`SexyAppBase` 基类；
- `Sexy::Rect`、`Sexy::FRect`、`Sexy::Point`、`Sexy::FPoint` 四个通过 typedef 使用的模板值类型（字段由生成器补充）。

**只反射 public 成员。** 私有/受保护字段与方法、构造函数、析构函数、运算符、静态方法、模板成员函数、可变参数函数不进入元数据。方法参数/返回值仅支持带玩家语义的简单 ABI 类型：

- 数值、布尔、枚举；
- `std::string` / `std::string_view` / `const char*`；
- 已反射类的指针或引用（支持公开基类上行转换）；
- `void` 返回。

复杂参数/返回类型（如 `Sexy::Graphics*`、`WidgetManager*`、按值传递的自定义结构、非 const 原始引用等）会被安全跳过，不生成不可调用包装。当前生成快照中有少数“声明但未实现”的方法被 `tools/gen_lua_reflection.py` 的 `SKIP_UNDEFINED_METHODS` 排除。

### 安全边界（重要）

- 句柄是**非拥有、无生命周期追踪**的裸指针包装；Lua GC 不会延迟或释放游戏对象。字段指向的 Plant/Zombie/Projectile/Screen 被游戏释放后，旧句柄立即成为悬空指针，通过它读字段或调方法可能崩溃。
- 直接写字段会绕过游戏自身校验；调用方法会以主线程同步执行任意公开游戏代码。它们不是“只读安全操作”。
- `from_address` 不验证地址；只能用于你自己确定有效的地址。
- Lua 代码在游戏主线程的 `on_tick` / `on_imgui` 中运行；不要在 HTTP/LLM 工作线程回调中直接访问反射对象。
- 仅用于本地单机研究与调试；不要把它暴露给不可信脚本。

## `on_imgui()` 自定义界面

脚本可定义全局函数：

```lua
function on_imgui()
    if imgui.TreeNodeEx("Live objects", ImGuiTreeNodeFlags_OpenOnArrow) then
        imgui.TextUnformatted("...")
        imgui.TreePop()
    end
end
```

- 只要 `on_imgui` 存在，Lua VM Manager 在绘制该脚本页时每帧调用它；此时不会调用旧的 `ui_layout()`。
- 宿主负责 `Lua VM Manager` 窗口与 `NewFrame`/`Render` 帧边界；脚本不要调用 `imgui.NewFrame`、`EndFrame`、`Render`（宿主已把对应绑定置为 `nil`）。
- API v10 提供 `pvz.ui_input_text(label, value[, width])` 与
  `pvz.ui_input_text_multiline(label, value[, width[, height]])`，在
  `on_imgui` 帧内返回 `(new_value, changed)`，用于自定义输入框/控制台。
- `imgui` 全局函数与 `ImGui*` 常量由现有 gomgen 绑定提供；`ImVec2` 按绑定的多参数形式传入，例如 `imgui.BeginChild("tree", 0, 0, ImGuiChildFlags_Borders)`。
- 所有 `TreeNodeEx` 返回 true 时必须有配对 `TreePop()`；`BeginChild` 后必须 `EndChild()`。
- 脚本错误会像旧界面回调一样使该脚本进入错误状态，并可在 Lua VM Manager 中重载。

## Object Browser 插件

源码：[`scripts/object_browser`](../scripts/object_browser/)

使用：

1. 把 `scripts/object_browser` 复制到 `%APPDATA%\io.github.wzsqkzqk\PvZPortable\scripts\object_browser\`（或 Android 的对应 `files/scripts/`）。
2. 在游戏 Options 中启用 **Lua VM (ImGui)**。
3. 在 Lua VM Manager 选择 **Object Browser** 页签。

界面：

- **Live objects**：从 `LawnApp` 与 `Board` 入口展开。字段值只有在父节点已经打开时才读取；读到对象/数组值时再生成可展开节点。对象会显示类名与地址，重复指向当前路径的引用显示 `<cycle>`。
- **Classes**：只列出类名；展开一个类时才调用 `class_info()` 并显示 Bases / Fields / Methods。Fields 显示类型、可写标记与声明类；Methods 显示所有可调用重载签名。
- **Quick-use**：字段行带 `get` / `set`（可写时）按钮，方法行带 `call` 按钮。点击按钮会把对应类/实参占位路径写入底部 Lua 控制台；实时视图中的按钮使用从 `pvz.reflect.app()` / `pvz.reflect.board()` 开始的真实访问路径。控制台可编辑、复制并 `Run`；`app`、`board`、`obj`、`R` 是当前执行环境的快捷变量，`obj` 默认指向 `board`（没有棋盘时指向 `app`）。

树本身只读：不自动调用 `pvz.reflect.set()` 或对象方法。只有你在控制台明确按 `Run` 时，输入的 Lua 才会执行并修改游戏状态；读取悬空对象仍可能崩溃，因此建议暂停游戏再检查动态对象。插件说明见 [scripts/object_browser/README.md](../scripts/object_browser/README.md)。

## 重新生成元数据

生成文件已提交，正常构建不需要 Python/libclang：

- [`src/Plugin/PvzpLuaReflectionTypes.inc`](../src/Plugin/PvzpLuaReflectionTypes.inc)
- [`src/Plugin/PvzpLuaReflectionData.inc`](../src/Plugin/PvzpLuaReflectionData.inc)
- [`src/Plugin/PvzpLuaReflectionHeaders.inc`](../src/Plugin/PvzpLuaReflectionHeaders.inc)

修改游戏类公开成员或新增类后，在开发机安装 `libclang` 并重新运行生成器：

```powershell
python -m pip install libclang
$env:PATH = 'D:\Runtime\msys64\ucrt64\bin;' + $env:PATH
python tools/gen_lua_reflection.py --cxx 'D:\Runtime\msys64\ucrt64\bin\c++.exe'
```

生成器会自己生成 `build/lua_reflection_umbrella.cpp`、探测编译器标准头、打印覆盖统计与因不支持类型而跳过的方法/字段。运行时见：

- [`src/Plugin/PvzpLuaReflection.h`](../src/Plugin/PvzpLuaReflection.h)
- [`src/Plugin/PvzpLuaReflection.cpp`](../src/Plugin/PvzpLuaReflection.cpp)

验证：

- `tests/lua/object_browser_smoke.lua` 用模拟的 ImGui / `pvz.reflect` 验证浏览器懒加载、树栈配对和只读路径，任意 Lua 5.4 解释器可运行。
- `tests/reflection_smoke.cpp` 是开发期 C++/Lua 集成断言：通过 `from_address` 把真实 `Sexy::Color` / `Sexy::Rect` 对象交给 Lua，检查字段读写、方法调用、元数据、错误与基类信息；不启动游戏即可验证反射运行时。
