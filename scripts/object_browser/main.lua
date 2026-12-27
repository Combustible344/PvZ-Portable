-- Object Browser: lazy tree + quick-use console for pvz.reflect.
--
-- The tree is read-only and expands lazily. Clicking get/set/call inserts a
-- ready-to-edit Lua expression into the console; the console runs Lua only
-- when the user presses Run.

local M = {
    mode = "live",
    command = "",
    output = {},
    consoleEnv = nil,
}

local info_cache = {}
local class_names_cache = nil
local MAX_DEPTH = 12
local frameSerial = 0

local function open_flags(default_open)
    local flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth
    if default_open then
        flags = flags | ImGuiTreeNodeFlags_DefaultOpen
    end
    return flags
end

local function class_info(name)
    local cached = info_cache[name]
    if cached == nil then
        local ok, info = pcall(pvz.reflect.class_info, name)
        cached = (ok and info) or false
        info_cache[name] = cached
    end
    return cached or nil
end

local function object_identity(value)
    local ok, name = pcall(pvz.reflect.class_of, value)
    if not ok or type(name) ~= "string" then
        return nil
    end
    local ok2, address = pcall(pvz.reflect.address, value)
    if not ok2 then
        address = 0
    end
    return name .. "@" .. tostring(address), name, address
end

local function scalar_text(value)
    local kind = type(value)
    if kind == "string" then
        local short = value:gsub("[\r\n]", " ")
        if #short > 96 then
            short = short:sub(1, 93) .. "..."
        end
        return '"' .. short:gsub('"', '\\"') .. '"'
    end
    if kind == "boolean" or kind == "number" or kind == "nil" then
        return tostring(value)
    end
    if kind == "table" then
        return string.format("table[%d]", #value)
    end
    return "<" .. kind .. ">"
end

local function trim(text)
    return (tostring(text or ""):gsub("^%s+", ""):gsub("%s+$", ""))
end

local function placeholder_for_type(type_name)
    local t = tostring(type_name or ""):lower()
    if t:find("string", 1, true) or t:find("char", 1, true) then
        return '"text"'
    end
    if t:find("bool", 1, true) then
        return "true"
    end
    if t:find("*", 1, true) or t:find("&", 1, true)
        or t:find("unique_ptr", 1, true) or t:find("shared_ptr", 1, true) then
        return "nil"
    end
    return "0"
end

local function placeholder_for_param(raw_type)
    return placeholder_for_type(raw_type)
end

local function method_snippet(expr, method, signature)
    local inside = tostring(signature or ""):match("%((.-)%)")
    local args = {}
    if inside ~= nil and trim(inside) ~= "" then
        for part in (inside .. ","):gmatch("(.-),") do
            args[#args + 1] = placeholder_for_param(part)
        end
    end
    return string.format("%s:%s(%s)", expr, tostring(method.name), table.concat(args, ", "))
end

local function usage_button(label, command)
    frameSerial = frameSerial + 1
    if imgui.SmallButton(label .. "##use_" .. frameSerial) then
        M.command = command
    end
end

local function draw_usage_pair(usage)
    if usage == nil then
        return
    end
    if usage.read ~= nil then
        imgui.SameLine()
        usage_button("get", usage.read)
    end
    if usage.write ~= nil then
        imgui.SameLine()
        usage_button("set", usage.write)
    end
end

local function draw_field_usage(expr, field)
    usage_button("get", expr .. "." .. field.name)
    if field.writable then
        imgui.SameLine()
        usage_button("set", expr .. "." .. field.name .. " = " .. placeholder_for_type(field.type))
    end
end

local function push_output(line)
    M.output[#M.output + 1] = tostring(line)
    while #M.output > 40 do
        table.remove(M.output, 1)
    end
end

local function format_console_value(value)
    local kind = type(value)
    if kind == "string" then
        local short = value:gsub("[\r\n]", " ")
        if #short > 300 then
            short = short:sub(1, 297) .. "..."
        end
        return '"' .. short:gsub('"', '\\"') .. '"'
    end
    if kind == "userdata" then
        local key, name, address = object_identity(value)
        if key then
            return string.format("%s @ 0x%X", name, address)
        end
    elseif kind == "table" then
        return string.format("table[%d]", #value)
    end
    return tostring(value)
end

local function get_console_env()
    if M.consoleEnv == nil then
        M.consoleEnv = setmetatable({}, { __index = _G })
    end
    local env = M.consoleEnv
    env.pvz = pvz
    env.R = pvz.reflect
    env.app = pvz.reflect.app()
    env.board = pvz.reflect.board()
    if env.obj == nil then
        env.obj = env.board or env.app
    end
    return env
end

local function run_console()
    local code = M.command
    if type(code) ~= "string" or not code:match("%S") then
        push_output("(console is empty)")
        return
    end
    local env = get_console_env()
    local chunk, err = load("return " .. code, "=reflection_console", "t", env)
    if chunk == nil then
        chunk, err = load(code, "=reflection_console", "t", env)
    end
    if chunk == nil then
        push_output("error: " .. tostring(err))
        return
    end
    local results = table.pack(xpcall(chunk, debug.traceback))
    if not results[1] then
        push_output("error: " .. tostring(results[2]))
        return
    end
    if results.n <= 1 then
        push_output("ok")
        return
    end
    local parts = {}
    for i = 2, results.n do
        parts[#parts + 1] = format_console_value(results[i])
    end
    push_output(table.concat(parts, "\t"))
end

local draw_value

local function draw_methods(info, expr)
    local methods = info.methods or {}
    local label = string.format("Methods (%d)", #methods)
    if not imgui.TreeNodeEx(label, open_flags(false)) then
        return
    end
    for i = 1, #methods do
        local method = methods[i]
        local signatures = tostring(method.signatures or method.name or "")
        for line in (signatures .. "\n"):gmatch("(.-)\n") do
            if line ~= "" then
                imgui.TextUnformatted(line .. "    [" .. tostring(method.owner or "?") .. "]")
                imgui.SameLine()
                usage_button("call", method_snippet(expr, method, line))
            end
        end
    end
    imgui.TreePop()
end

local function draw_fields_metadata(info)
    local fields = info.fields or {}
    local label = string.format("Fields (%d)", #fields)
    if not imgui.TreeNodeEx(label, open_flags(false)) then
        return
    end
    for i = 1, #fields do
        local field = fields[i]
        local line = string.format("%s : %s [%s]%s",
            tostring(field.name), tostring(field.type),
            field.writable and "w" or "r",
            field.owner ~= info.name and (" (" .. tostring(field.owner) .. ")") or "")
        imgui.TextUnformatted(line)
        imgui.SameLine()
        draw_field_usage("obj", field)
    end
    imgui.TreePop()
end

local function draw_object_body(object, info, depth, active, expr)
    local fields = info.fields or {}
    for i = 1, #fields do
        local field = fields[i]
        local fieldExpr = expr .. "." .. field.name
        local label = string.format("%s : %s", tostring(field.name), tostring(field.type))
        local usage = { read = fieldExpr }
        if field.writable then
            usage.write = fieldExpr .. " = " .. placeholder_for_type(field.type)
        end
        local ok, value = pcall(function()
            return object[field.name]
        end)
        if ok then
            draw_value(label, value, depth + 1, active, usage, fieldExpr)
        else
            imgui.TextUnformatted(label .. " = <error: " .. tostring(value) .. ">")
            draw_usage_pair(usage)
        end
    end
    draw_methods(info, expr)
end

draw_value = function(label, value, depth, active, usage, expr)
    local kind = type(value)
    if kind == "userdata" then
        local key, name, address = object_identity(value)
        if key then
            if depth > MAX_DEPTH then
                imgui.TextUnformatted(label .. " = <depth limit> " .. name)
                draw_usage_pair(usage)
                return
            end
            if active[key] then
                imgui.TextUnformatted(label .. " = <cycle> " .. name)
                draw_usage_pair(usage)
                return
            end
            local heading = string.format("%s = %s @ 0x%X", label, name, address)
            local opened = imgui.TreeNodeEx(heading, open_flags(false))
            draw_usage_pair(usage)
            if opened then
                active[key] = true
                local info = class_info(name)
                if info ~= nil then
                    draw_object_body(value, info, depth, active, expr or "obj")
                else
                    imgui.TextUnformatted("(no metadata for " .. name .. ")")
                end
                active[key] = nil
                imgui.TreePop()
            end
            return
        end
    elseif kind == "table" then
        if depth > MAX_DEPTH then
            imgui.TextUnformatted(label .. " = <depth limit> table")
            draw_usage_pair(usage)
            return
        end
        local heading = string.format("%s = table[%d]", label, #value)
        local opened = imgui.TreeNodeEx(heading, open_flags(false))
        draw_usage_pair(usage)
        if opened then
            for i = 1, #value do
                draw_value("[" .. i .. "]", value[i], depth + 1, active, nil,
                    (expr or "obj") .. "[" .. i .. "]")
            end
            imgui.TreePop()
        end
        return
    end
    imgui.TextUnformatted(label .. " = " .. scalar_text(value))
    draw_usage_pair(usage)
end

local function draw_class_node(name)
    if not imgui.TreeNodeEx(name, open_flags(false)) then
        return
    end
    local info = class_info(name)
    if info == nil then
        imgui.TextUnformatted("(metadata unavailable)")
        imgui.TreePop()
        return
    end
    local bases = info.bases or {}
    if #bases > 0 and imgui.TreeNodeEx(string.format("Bases (%d)", #bases), open_flags(false)) then
        for i = 1, #bases do
            imgui.TextUnformatted(tostring(bases[i]))
        end
        imgui.TreePop()
    end
    draw_fields_metadata(info)
    draw_methods(info, "obj")
    imgui.TreePop()
end

local function draw_live_view()
    local active = {}
    local ok, app = pcall(pvz.reflect.app)
    if ok and app ~= nil then
        draw_value("LawnApp", app, 0, active, nil, "pvz.reflect.app()")
    else
        imgui.TextUnformatted("LawnApp is unavailable.")
    end
    local okBoard, board = pcall(pvz.reflect.board)
    if okBoard and board ~= nil then
        draw_value("Board (shortcut)", board, 0, active, nil, "pvz.reflect.board()")
    end
end

local function draw_class_view()
    if class_names_cache == nil then
        local ok, names = pcall(pvz.reflect.class_names)
        class_names_cache = (ok and names) or {}
    end
    local names = class_names_cache
    if imgui.TreeNodeEx(string.format("Reflected classes (%d)", #names), open_flags(true)) then
        for i = 1, #names do
            draw_class_node(names[i])
        end
        imgui.TreePop()
    end
end

local function draw_console()
    imgui.Separator()
    imgui.TextUnformatted("Quick-use console  |  shortcuts: app, board, obj, R")
    local newCommand, _ = pvz.ui_input_text_multiline(
        "##object_browser_console_input", M.command or "", 0, 64)
    if type(newCommand) == "string" then
        M.command = newCommand
    end
    if imgui.Button("Run##object_browser_console_run") then
        run_console()
    end
    imgui.SameLine()
    if imgui.Button("Copy##object_browser_console_copy") then
        imgui.SetClipboardText(M.command or "")
    end
    imgui.SameLine()
    if imgui.Button("Clear output##object_browser_console_clear") then
        M.output = {}
    end

    imgui.BeginChild("pvz_object_browser_console_output", 0, 76, ImGuiChildFlags_Borders)
    local output = M.output
    for i = #output, math.max(1, #output - 19), -1 do
        imgui.TextWrapped(tostring(output[i]))
    end
    imgui.EndChild()
end

function on_load()
    pvz.log("OBJECT_BROWSER loaded api=" .. tostring(pvz.api_version))
end

function on_imgui()
    if pvz.reflect == nil then
        imgui.TextUnformatted("pvz.reflect is not installed in this host.")
        return
    end
    frameSerial = 0

    if imgui.Button("Live objects##object_browser_live") then
        M.mode = "live"
    end
    imgui.SameLine()
    if imgui.Button("Classes##object_browser_classes") then
        M.mode = "classes"
    end
    imgui.SameLine()
    imgui.TextUnformatted("mode: " .. M.mode)

    imgui.TextWrapped("Read-only lazy tree. Click get/set/call to load a Lua expression into the console; Run executes it. Objects are non-owning live handles.")
    imgui.Separator()

    local hasConsole = type(pvz.ui_input_text_multiline) == "function"
    imgui.BeginChild("pvz_object_browser_tree", 0, hasConsole and -220 or 0, ImGuiChildFlags_Borders)
    if M.mode == "classes" then
        draw_class_view()
    else
        draw_live_view()
    end
    imgui.EndChild()
    if hasConsole then
        draw_console()
    else
        imgui.TextWrapped("The quick-use console requires host API v10 (pvz.ui_input_text_multiline).")
    end
end
