-- Object Browser: lazy tree for the pvz.reflect live-object layer.
--
-- Everything below the top-level nodes is evaluated only when its ImGui tree
-- node is open and expanded. The browser is read-only: it uses field getters
-- and class metadata, never pvz.reflect.set() or game methods.

local M = {
    mode = "live",
}

local info_cache = {}
local class_names_cache = nil
local MAX_DEPTH = 12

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

local draw_value

local function draw_methods(info)
    local methods = info.methods or {}
    local label = string.format("Methods (%d)  -- view only", #methods)
    if not imgui.TreeNodeEx(label, open_flags(false)) then
        return
    end
    for i = 1, #methods do
        local method = methods[i]
        local signatures = tostring(method.signatures or method.name or "")
        for line in (signatures .. "\n"):gmatch("(.-)\n") do
            if line ~= "" then
                imgui.TextUnformatted(line .. "    [" .. tostring(method.owner or "?") .. "]")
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
    end
    imgui.TreePop()
end

local function draw_object_body(object, info, depth, active)
    local fields = info.fields or {}
    for i = 1, #fields do
        local field = fields[i]
        local label = string.format("%s : %s", tostring(field.name), tostring(field.type))
        local ok, value = pcall(function()
            return object[field.name]
        end)
        if ok then
            draw_value(label, value, depth + 1, active)
        else
            imgui.TextUnformatted(label .. " = <error: " .. tostring(value) .. ">")
        end
    end
    draw_methods(info)
end

draw_value = function(label, value, depth, active)
    local kind = type(value)
    if kind == "userdata" then
        local key, name, address = object_identity(value)
        if key then
            if depth > MAX_DEPTH then
                imgui.TextUnformatted(label .. " = <depth limit> " .. name)
                return
            end
            if active[key] then
                imgui.TextUnformatted(label .. " = <cycle> " .. name)
                return
            end
            local heading = string.format("%s = %s @ 0x%X", label, name, address)
            if imgui.TreeNodeEx(heading, open_flags(false)) then
                active[key] = true
                local info = class_info(name)
                if info ~= nil then
                    draw_object_body(value, info, depth, active)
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
            return
        end
        local heading = string.format("%s = table[%d]", label, #value)
        if imgui.TreeNodeEx(heading, open_flags(false)) then
            for i = 1, #value do
                draw_value("[" .. i .. "]", value[i], depth + 1, active)
            end
            imgui.TreePop()
        end
        return
    end
    imgui.TextUnformatted(label .. " = " .. scalar_text(value))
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
    draw_methods(info)
    imgui.TreePop()
end

local function draw_live_view()
    local active = {}
    local ok, app = pcall(pvz.reflect.app)
    if ok and app ~= nil then
        draw_value("LawnApp", app, 0, active)
    else
        imgui.TextUnformatted("LawnApp is unavailable.")
    end
    local okBoard, board = pcall(pvz.reflect.board)
    if okBoard and board ~= nil then
        draw_value("Board (shortcut)", board, 0, active)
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

function on_load()
    pvz.log("OBJECT_BROWSER loaded api=" .. tostring(pvz.api_version))
end

function on_imgui()
    if pvz.reflect == nil then
        imgui.TextUnformatted("pvz.reflect is not installed in this host.")
        return
    end

    if imgui.Button("Live objects##object_browser_live") then
        M.mode = "live"
    end
    imgui.SameLine()
    if imgui.Button("Classes##object_browser_classes") then
        M.mode = "classes"
    end
    imgui.SameLine()
    imgui.TextUnformatted("mode: " .. M.mode)

    imgui.TextWrapped("Read-only lazy view. Objects are live, non-owning handles; field getters run when a node is expanded. Pause the game before inspecting dynamic objects.")
    imgui.Separator()

    imgui.BeginChild("pvz_object_browser_tree", 0, 0, ImGuiChildFlags_Borders)
    if M.mode == "classes" then
        draw_class_view()
    else
        draw_live_view()
    end
    imgui.EndChild()
end
