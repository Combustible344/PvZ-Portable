-- Standalone Lua smoke test for scripts/object_browser/main.lua.
-- Run from the repository root with a Lua 5.4 interpreter:
--     lua tests/lua/object_browser_smoke.lua
-- It mocks ImGui and pvz.reflect; it does not launch the game.

local appFile = assert(io.tmpfile())
local boardFile = assert(io.tmpfile())

local appValues = {
    mBoard = boardFile,
    mWidth = 800,
    mTitle = "test",
}
local boardValues = {
    mSunMoney = 50,
    mPlants = { appFile, boardFile },
    mPaused = false,
    mApp = appFile,
}
debug.setmetatable(appFile, { __index = function(_, key) return appValues[key] end })
debug.setmetatable(boardFile, { __index = function(_, key) return boardValues[key] end })

local identities = {
    [appFile] = { name = "LawnApp", address = 0x1000 },
    [boardFile] = { name = "Board", address = 0x2000 },
}

local infoCalls = {}
local classNamesCalls = 0
local classInfo = {
    Board = {
        name = "Board",
        bases = {},
        fields = {
            { name = "mSunMoney", type = "int", owner = "Board", writable = true },
            { name = "mPlants", type = "std::vector<Plant*>", owner = "Board", writable = false },
            { name = "mPaused", type = "bool", owner = "Board", writable = true },
            { name = "mApp", type = "LawnApp *", owner = "Board", writable = false },
        },
        methods = {
            { name = "Update", owner = "Board", signatures = "void Update()" },
            {
                name = "MouseDown",
                owner = "Board",
                signatures = "void MouseDown(int x, int y, int clickCount)\nvoid MouseDown(int x, int y)",
            },
        },
    },
    LawnApp = {
        name = "LawnApp",
        bases = { "SexyAppBase" },
        fields = {
            { name = "mBoard", type = "Board *", owner = "LawnApp", writable = false },
            { name = "mWidth", type = "int", owner = "LawnApp", writable = true },
            { name = "mTitle", type = "std::string", owner = "LawnApp", writable = true },
        },
        methods = {
            { name = "Update", owner = "LawnApp", signatures = "void Update()" },
        },
    },
}

local imguiState = {
    openPatterns = {},
    buttons = {},
    texts = {},
    nodeTrue = 0,
    pops = 0,
    childBegins = 0,
    childEnds = 0,
}

local function shouldOpen(label)
    for _, pattern in ipairs(imguiState.openPatterns) do
        if string.find(label, pattern, 1, true) then
            return true
        end
    end
    return false
end

imgui = {
    TreeNodeEx = function(label, _flags)
        local isOpen = shouldOpen(label)
        if isOpen then
            imguiState.nodeTrue = imguiState.nodeTrue + 1
        end
        return isOpen
    end,
    TreePop = function()
        imguiState.pops = imguiState.pops + 1
    end,
    TextUnformatted = function(text)
        imguiState.texts[#imguiState.texts + 1] = text
    end,
    TextWrapped = function(text)
        imguiState.texts[#imguiState.texts + 1] = text
    end,
    Button = function(label)
        return imguiState.buttons[label] == true
    end,
    SmallButton = function(_label)
        return false
    end,
    SetClipboardText = function(_text) end,
    SameLine = function() end,
    Separator = function() end,
    BeginChild = function()
        imguiState.childBegins = imguiState.childBegins + 1
        return true
    end,
    EndChild = function()
        imguiState.childEnds = imguiState.childEnds + 1
    end,
}

pvz = {
    api_version = 10,
    logs = {},
    log = function(text)
        pvz.logs[#pvz.logs + 1] = tostring(text)
    end,
    reflect = {
        class_names = function()
            classNamesCalls = classNamesCalls + 1
            return { "Board", "LawnApp" }
        end,
        class_info = function(name)
            infoCalls[name] = (infoCalls[name] or 0) + 1
            return classInfo[name]
        end,
        app = function()
            return appFile
        end,
        board = function()
            return boardFile
        end,
        class_of = function(value)
            return identities[value] and identities[value].name or nil
        end,
        address = function(value)
            return identities[value] and identities[value].address or 0
        end,
    },
    ui_input_text_multiline = function(_label, value, _width, _height)
        if imguiState.consoleInput ~= nil then
            return imguiState.consoleInput, true
        end
        return value, false
    end,
}

ImGuiTreeNodeFlags_OpenOnArrow = 1
ImGuiTreeNodeFlags_SpanAvailWidth = 2
ImGuiTreeNodeFlags_DefaultOpen = 4
ImGuiChildFlags_Borders = 8

assert(loadfile("scripts/object_browser/main.lua"))()
assert(type(on_imgui) == "function")

local function resetFrame()
    imguiState.nodeTrue = 0
    imguiState.pops = 0
    imguiState.childBegins = 0
    imguiState.childEnds = 0
    imguiState.texts = {}
end

local function frame(patterns, buttons)
    resetFrame()
    imguiState.openPatterns = patterns or {}
    imguiState.buttons = buttons or {}
    on_imgui()
    assert(imguiState.nodeTrue == imguiState.pops, "unbalanced TreePop")
    assert(imguiState.childBegins == imguiState.childEnds and imguiState.childBegins >= 1,
        "unbalanced child")
end

local function hasText(needle)
    for _, text in ipairs(imguiState.texts) do
        if string.find(text, needle, 1, true) then
            return true
        end
    end
    return false
end

-- Closed trees do not request any class metadata.
frame({}, {})
assert((infoCalls.LawnApp or 0) == 0 and (infoCalls.Board or 0) == 0)
assert(classNamesCalls == 0)

-- Expanding LawnApp reads its fields but does not load nested Board metadata.
frame({ "LawnApp =" }, {})
assert(infoCalls.LawnApp == 1)
assert((infoCalls.Board or 0) == 0)

-- Expanding the nested Board loads Board metadata once; the back-reference to
-- LawnApp is stopped as a cycle on the current path.
frame({ "LawnApp =", "Board @" }, {})
assert(infoCalls.Board == 1)
assert(infoCalls.LawnApp == 1)
assert(hasText("<cycle> LawnApp"))
assert(hasText("mSunMoney : int = 50"))

-- Switching to class mode loads the class list, not per-class metadata.
frame({}, { ["Classes##object_browser_classes"] = true })
assert(classNamesCalls == 1)
assert(infoCalls.LawnApp == 1 and infoCalls.Board == 1)

-- A closed class root does not request metadata.
frame({}, {})
assert(infoCalls.LawnApp == 1 and infoCalls.Board == 1)

-- Expanding Board in class mode reuses cached metadata and shows fields/methods.
frame({ "Reflected classes", "Board", "Fields (4)", "Methods (2)" }, {})
assert(infoCalls.Board == 1)
assert(hasText("mSunMoney : int [w]"))
assert(hasText("void MouseDown(int x, int y, int clickCount)"))

-- Running an expression in the quick-use console uses the reflection handles.
imguiState.consoleInput = "app.mWidth + 7"
frame({}, { ["Run##object_browser_console_run"] = true })
assert(hasText("807"))

print("object_browser_smoke: OK")
