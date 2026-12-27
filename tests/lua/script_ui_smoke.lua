-- Smoke tests for the migrated on_imgui() tabs of the bundled plugins.
-- The ImGui and pvz globals are mocked; no game or window is required.

local PASSWORD_FLAG = 1
local READONLY_FLAG = 2

local function new_imgui()
    local mock = {
        texts = {},
        inputs = {},
        multilines = {},
        checkboxes = {},
        buttons = {},
        widths = {},
        nextInputs = {},
        nextCheckboxes = {},
        nextButtons = {},
        availWidth = 360,
        availHeight = 200,
        imgui = {},
    }

    function mock.reset_frame()
        mock.texts = {}
        mock.inputs = {}
        mock.multilines = {}
        mock.checkboxes = {}
        mock.buttons = {}
        mock.widths = {}
    end

    function mock.imgui.TextUnformatted(text)
        mock.texts[#mock.texts + 1] = tostring(text)
    end

    function mock.imgui.Separator() end

    function mock.imgui.SetNextItemWidth(width)
        mock.widths[#mock.widths + 1] = width
    end

    function mock.imgui.InputText(label, value, flags)
        local changed = false
        if mock.nextInputs[label] ~= nil then
            value = mock.nextInputs[label]
            mock.nextInputs[label] = nil
            changed = true
        end
        mock.inputs[#mock.inputs + 1] = {
            label = label,
            value = value,
            flags = flags,
            changed = changed,
        }
        return value, changed
    end

    function mock.imgui.InputTextMultiline(label, value, width, height, flags)
        mock.multilines[#mock.multilines + 1] = {
            label = label,
            value = value,
            width = width,
            height = height,
            flags = flags,
        }
        return value, false
    end

    function mock.imgui.Checkbox(label, value)
        local changed = false
        if mock.nextCheckboxes[label] ~= nil then
            value = mock.nextCheckboxes[label]
            mock.nextCheckboxes[label] = nil
            changed = true
        end
        mock.checkboxes[#mock.checkboxes + 1] = {
            label = label,
            value = value,
            changed = changed,
        }
        return changed, value
    end

    function mock.imgui.Button(label)
        local pressed = mock.nextButtons[label] == true
        mock.nextButtons[label] = nil
        mock.buttons[#mock.buttons + 1] = {
            label = label,
            pressed = pressed,
        }
        return pressed
    end

    function mock.imgui.GetContentRegionAvail()
        return mock.availWidth, mock.availHeight
    end

    return mock
end

local function new_fake_io()
    local files = {}
    local io_mock = {}

    function io_mock.open(path, mode)
        if mode == "r" then
            local content = files[path]
            if content == nil then
                return nil, path .. ": not found"
            end
            local file = {}
            function file:lines()
                local position = 1
                return function()
                    if position > #content then
                        return nil
                    end
                    local newline = content:find("\n", position, true)
                    local line
                    if newline then
                        line = content:sub(position, newline - 1)
                        position = newline + 1
                    else
                        line = content:sub(position)
                        position = #content + 1
                    end
                    return (line:gsub("\r$", ""))
                end
            end
            function file:read()
                return content
            end
            function file:close() end
            return file
        end
        if mode == "w" then
            local parts = {}
            local file = {}
            function file:write(...)
                for i = 1, select("#", ...) do
                    parts[#parts + 1] = tostring(select(i, ...))
                end
            end
            function file:close()
                files[path] = table.concat(parts)
            end
            return file
        end
        error("unsupported mode " .. tostring(mode))
    end

    return io_mock, files
end

local pvz_logs = {}

local function new_pvz(script_dir)
    return {
        api_version = 10,
        script_dir = script_dir,
        scripts_dir = "/fake",
        logs = {},
        log = function(text)
            pvz_logs[#pvz_logs + 1] = tostring(text)
        end,
    }
end

local function load_script(path, mock, pvz, fakeIo)
    local env = setmetatable({
        imgui = mock.imgui,
        pvz = pvz,
        io = fakeIo,
        ImGuiInputTextFlags_Password = PASSWORD_FLAG,
        ImGuiInputTextFlags_ReadOnly = READONLY_FLAG,
    }, { __index = _G })
    local chunk, loadError = loadfile(path, "t", env)
    assert(chunk, loadError)
    chunk()
    return env
end

local function find_entry(records, label)
    for _, entry in ipairs(records) do
        if entry.label == label then
            return entry
        end
    end
    return nil
end

local function has_text(mock, expected)
    for _, text in ipairs(mock.texts) do
        if text:find(expected, 1, true) then
            return true
        end
    end
    return false
end

local function test_autoplay()
    pvz_logs = {}
    local mock = new_imgui()
    local fakeIo, files = new_fake_io()
    local pvz = new_pvz("/fake/autoplay")
    pvz.on = function() return 1 end
    pvz.off = function() end
    pvz.board = function() return nil end
    pvz.app = function() return nil end
    pvz.pause = function() return true end

    local script = load_script("scripts/autoplay/main.lua", mock, pvz, fakeIo)
    assert(type(script.on_imgui) == "function", "autoplay on_imgui")
    assert(script.ui_layout == nil, "autoplay ui_layout remains")
    assert(script.on_ui_event == nil, "autoplay on_ui_event remains")
    assert(type(script.on_load) == "function")
    script.on_load()

    mock.reset_frame()
    script.on_imgui()
    assert(has_text(mock, "Waiting for a playing board..."))
    assert(find_entry(mock.inputs, "Base URL##autoplay_llm_url"), "autoplay Base URL input")
    assert(find_entry(mock.inputs, "Model##autoplay_llm_model"), "autoplay Model input")
    assert(find_entry(mock.inputs, "API key##autoplay_llm_api_key"), "autoplay API key input")
    assert(#mock.widths == 3 and mock.widths[1] == -1, "autoplay input widths")
    assert(find_entry(mock.checkboxes, "Autoplay enabled##autoplay_enabled").value == false)
    assert(find_entry(mock.checkboxes, "Show raw content##autoplay_show_raw").value == false)
    assert(find_entry(mock.buttons, "Clear logs##autoplay_clear_log").pressed == false)

    mock.nextInputs["Base URL##autoplay_llm_url"] = "https://example.test/v1"
    mock.nextInputs["Model##autoplay_llm_model"] = "test-model"
    mock.nextInputs["API key##autoplay_llm_api_key"] = "sk-test"
    mock.reset_frame()
    script.on_imgui()
    assert(find_entry(mock.inputs, "API key##autoplay_llm_api_key").flags == PASSWORD_FLAG,
        "autoplay API key must use the password flag")
    local config = files["/fake/autoplay/llm_config.txt"]
    assert(config, "autoplay config was not saved")
    assert(config:find("url=https://example.test/v1", 1, true), "autoplay saved URL")
    assert(config:find("model=test-model", 1, true), "autoplay saved model")
    assert(config:find("api_key=sk-test", 1, true), "autoplay saved API key")

    mock.nextCheckboxes["Autoplay enabled##autoplay_enabled"] = true
    mock.reset_frame()
    script.on_imgui()
    assert(find_entry(mock.checkboxes, "Autoplay enabled##autoplay_enabled").value == true)
    local logBox = find_entry(mock.multilines, "##autoplay_log")
    assert(logBox and logBox.flags == READONLY_FLAG, "autoplay log must be read-only")
    assert(logBox.width == 360 and logBox.height == 200, "autoplay log size")
    assert(logBox.value:find("^autoplay enabled\n", 1), "autoplay newest log first")
    assert(logBox.value:find("loaded", 1, true), "autoplay loaded log")

    mock.nextCheckboxes["Autoplay enabled##autoplay_enabled"] = false
    mock.reset_frame()
    script.on_imgui()
    logBox = find_entry(mock.multilines, "##autoplay_log")
    assert(logBox.value:find("^autoplay disabled\n", 1), "autoplay disabled log")
    assert(find_entry(mock.checkboxes, "Autoplay enabled##autoplay_enabled").value == false)

    mock.nextCheckboxes["Autoplay enabled##autoplay_enabled"] = true
    mock.reset_frame()
    script.on_imgui()
    mock.nextCheckboxes["Show raw content##autoplay_show_raw"] = true
    mock.reset_frame()
    script.on_imgui()
    assert(find_entry(mock.checkboxes, "Show raw content##autoplay_show_raw").value == true)

    mock.nextButtons["Clear logs##autoplay_clear_log"] = true
    mock.reset_frame()
    script.on_imgui()
    assert(find_entry(mock.buttons, "Clear logs##autoplay_clear_log").pressed)
    logBox = find_entry(mock.multilines, "##autoplay_log")
    assert(logBox.value == "(no log yet)", "autoplay logs cleared")
end

local function test_wisdom()
    pvz_logs = {}
    local mock = new_imgui()
    local fakeIo, files = new_fake_io()
    local pvz = new_pvz("/fake/wisdom")
    pvz.on = function() return 1 end
    pvz.off = function() end
    pvz.board = function() return nil end
    pvz.set_tree_wisdom_text = function() end
    pvz.set_tree_wisdom_hold = function() end

    local script = load_script("scripts/wisdom/main.lua", mock, pvz, fakeIo)
    assert(type(script.on_imgui) == "function", "wisdom on_imgui")
    assert(script.ui_layout == nil, "wisdom ui_layout remains")
    assert(script.on_ui_event == nil, "wisdom on_ui_event remains")

    mock.reset_frame()
    script.on_imgui()
    assert(has_text(mock, "Tree of Wisdom - LLM oracle"))
    assert(has_text(mock, "Enter Tree of Wisdom mode to hear it."))
    local urlInput = find_entry(mock.inputs, "Base URL##wisdom_llm_url")
    assert(urlInput and urlInput.value == "https://api.openai.com/v1")
    assert(find_entry(mock.inputs, "Model##wisdom_llm_model"))
    assert(find_entry(mock.inputs, "API key##wisdom_llm_api_key").flags == PASSWORD_FLAG,
        "wisdom API key must use the password flag")
    assert(find_entry(mock.checkboxes, "Wisdom enabled##wisdom_enabled").value == true)

    mock.nextInputs["Base URL##wisdom_llm_url"] = "https://wisdom.example/v1"
    mock.nextInputs["Model##wisdom_llm_model"] = "wisdom-model"
    mock.nextInputs["API key##wisdom_llm_api_key"] = "wisdom-key"
    mock.reset_frame()
    script.on_imgui()
    local config = files["/fake/wisdom/llm_config.txt"]
    assert(config, "wisdom config was not saved")
    assert(config:find("url=https://wisdom.example/v1", 1, true), "wisdom saved URL")
    assert(config:find("model=wisdom-model", 1, true), "wisdom saved model")
    assert(config:find("api_key=wisdom-key", 1, true), "wisdom saved API key")

    mock.nextCheckboxes["Wisdom enabled##wisdom_enabled"] = false
    mock.reset_frame()
    script.on_imgui()
    assert(find_entry(mock.checkboxes, "Wisdom enabled##wisdom_enabled").value == false)
    local logBox = find_entry(mock.multilines, "##wisdom_log")
    assert(logBox and logBox.flags == READONLY_FLAG, "wisdom log must be read-only")
    assert(logBox.width == 360 and logBox.height == 200, "wisdom log size")
    assert(logBox.value:find("^wisdom disabled", 1), "wisdom newest log first")

    mock.nextCheckboxes["Wisdom enabled##wisdom_enabled"] = true
    mock.reset_frame()
    script.on_imgui()
    logBox = find_entry(mock.multilines, "##wisdom_log")
    assert(logBox.value:find("^wisdom enabled\n", 1), "wisdom enabled log")
end

test_autoplay()
test_wisdom()
print("script_ui_smoke: OK")
