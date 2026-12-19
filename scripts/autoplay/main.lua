-- PvZ-Portable autoplay plugin
--
-- This script only uses legal, visible game actions: seed packets are picked
-- through SeedPacket::MouseDown and planted through Board::MouseDownWithPlant,
-- so sun cost, cooldown, terrain and planting rules still apply.
--
-- The host calls on_tick about every 100 ms while SCENE_PLAYING is active.
-- The script stops acting in menus, dialogs, pause and award screens.

local S = {
    PEASHOOTER = 0,
    SUNFLOWER = 1,
    CHERRYBOMB = 2,
    WALLNUT = 3,
    POTATOMINE = 4,
    SNOWPEA = 5,
    REPEATER = 7,
    PUFFSHROOM = 8,
    SUNSHROOM = 9,
    FUMESHROOM = 10,
    ICESHROOM = 14,
    DOOMSHROOM = 15,
    LILYPAD = 16,
    SQUASH = 17,
    THREEPEATER = 18,
    JALAPENO = 20,
    SPIKEWEED = 21,
    TALLNUT = 23,
    PUMPKINSHELL = 30,
    CABBAGEPULT = 32,
    KERNELPULT = 34,
    FLOWERPOT = 33,
    MELONPULT = 39,
    GATLINGPEA = 40,
    TWINSUNFLOWER = 41,
    GLOOMSHROOM = 42,
    CATTAIL = 43,
    WINTERMELON = 44,
    SPIKEROCK = 46,
    COBCANNON = 47,
    IMITATER = 48,
}

local SEED_NAME = {}
for name, value in pairs(S) do
    SEED_NAME[value] = name
end

local SHOOTERS = {
    S.GATLINGPEA,
    S.WINTERMELON,
    S.MELONPULT,
    S.REPEATER,
    S.SNOWPEA,
    S.THREEPEATER,
    S.CABBAGEPULT,
    S.KERNELPULT,
    S.PEASHOOTER,
    S.PUFFSHROOM,
    S.FUMESHROOM,
    S.GLOOMSHROOM,
    S.CATTAIL,
}

local SUN_PLANTS = { S.SUNFLOWER, S.SUNSHROOM, S.TWINSUNFLOWER }
local INSTANT_PRIORITY = { S.CHERRYBOMB, S.JALAPENO, S.SQUASH, S.ICESHROOM, S.DOOMSHROOM }
local UPGRADES = {
    { from = S.SUNFLOWER, to = S.TWINSUNFLOWER },
    { from = S.REPEATER, to = S.GATLINGPEA },
    { from = S.MELONPULT, to = S.WINTERMELON },
    { from = S.FUMESHROOM, to = S.GLOOMSHROOM },
    { from = S.SPIKEWEED, to = S.SPIKEROCK },
}

local MAX_COLUMN = 8
local MAX_ROW = 5
local COL = { 0, 1, 2, 3, 4, 5, 6, 7, 8 }
local SHOOTER_COLS = { 2, 3, 4, 5, 6 }
local SUN_COLS = { 0, 1 }
local WALL_COL = 7

local state = {
    warned = {},
    enabled = false,
    logs = {},
    llm_url = "https://api.openai.com/v1",
    llm_model = "",
    llm_api_key = "",
}

local function load_llm_config()
    local aFile = io.open(pvz.script_dir .. "/llm_config.txt", "r")
    if aFile == nil then
        return
    end
    for aLine in aFile:lines() do
        aLine = aLine:gsub("\r$", "")
        local aKey, aValue = aLine:match("^([%w_]+)=(.*)$")
        if aValue ~= nil then
            aValue = aValue:match("^%s*(.-)%s*$")
        end
        if aKey == "url" then
            state.llm_url = aValue
        elseif aKey == "model" then
            state.llm_model = aValue
        elseif aKey == "api_key" then
            state.llm_api_key = aValue
        end
    end
    aFile:close()
end

local function save_llm_config()
    local aFile = io.open(pvz.script_dir .. "/llm_config.txt", "w")
    if aFile == nil then
        pvz.log("[autoplay] cannot write llm_config.txt")
        return
    end
    aFile:write("url=" .. state.llm_url .. "\n")
    aFile:write("model=" .. state.llm_model .. "\n")
    aFile:write("api_key=" .. state.llm_api_key .. "\n")
    aFile:close()
end

load_llm_config()

local function log(fmt, ...)
    local aText = string.format(fmt, ...)
    pvz.log("[autoplay] " .. aText)
    state.logs[#state.logs + 1] = aText
    if #state.logs > 80 then
        table.remove(state.logs, 1)
    end
end

local function short_text(value, max_length)
    local aText = tostring(value or ''):gsub('%s+', ' ')
    if #aText > max_length then
        aText = aText:sub(1, max_length) .. '...'
    end
    return aText
end

local function warn_once(key, fmt, ...)
    if state.warned[key]
        then
        return
    end
    state.warned[key] = true
    log(fmt, ...)
end

local function is_water_row(ctx, row)
    return (ctx.background == 2 or ctx.background == 3) and (row == 2 or row == 3)
end

local function base_seed_for(ctx, row)
    if ctx.background == 4 then
        return S.FLOWERPOT
    end
    if is_water_row(ctx, row) then
        return S.LILYPAD
    end
    return nil
end

local function seed_name(seed)
    return SEED_NAME[seed] or ("seed_" .. tostring(seed))
end

local function actual_seed(packet)
    if packet == nil or packet.seed_type == nil then
        return nil
    end
    if packet.seed_type == S.IMITATER and packet.imitater_type and packet.imitater_type >= 0 then
        return packet.imitater_type
    end
    return packet.seed_type
end

local function collect_packets()
    local by_seed = {}
    local count = pvz.seed_packet_count()
    for slot = 0, count - 1 do
        local packet = pvz.seed_packet(slot)
        local seed = actual_seed(packet)
        if seed ~= nil and seed >= 0 then
            local list = by_seed[seed]
            if list == nil then
                list = {}
                by_seed[seed] = list
            end
            list[#list + 1] = packet
        end
    end
    return by_seed
end

local function find_ready_packet(ctx, seed)
    local list = ctx.packets[seed]
    if list == nil then
        return nil
    end
    for _, packet in ipairs(list) do
        if packet.can_pickup then
            return packet
        end
    end
    return nil
end

local function use_packet(ctx, seed, packet, col, row)
    local before_sun = ctx.board.sun
    local ok, err = pvz.use_seed(packet.slot, col, row)
    if ok then
        log("planted %s at (%d,%d), sun %d -> %d",
            seed_name(seed), col, row, before_sun, before_sun - packet.cost)
        return true
    end
    return false, err
end

-- Try to plant one seed on an empty board cell. If the terrain needs a base
-- (Lily Pad in water or Flower Pot on the roof), place that first.
local function try_seed(ctx, seed, col, row)
    if col < 0 or col > MAX_COLUMN or row < 0 or row > MAX_ROW then
        return false
    end
    local packet = find_ready_packet(ctx, seed)
    if packet == nil then
        return false
    end

    local base_seed = base_seed_for(ctx, row)
    if base_seed ~= nil then
        local ok_base = pvz.can_plant(base_seed, col, row)
        if ok_base then
            local base_packet = find_ready_packet(ctx, base_seed)
            if base_packet == nil then
                return false
            end
            return use_packet(ctx, base_seed, base_packet, col, row)
        end
    end

    local ok_can, _ = pvz.can_plant(seed, col, row)
    if not ok_can then
        return false
    end
    return use_packet(ctx, seed, packet, col, row)
end

local function build_context(board, plants, zombies)
    local ctx = {
        board = board,
        background = board.background,
        packets = collect_packets(),
        by_type = {},
        taken = {},
        rows = {},
        proximity = {},
    }
    for row = 0, MAX_ROW do
        ctx.rows[row] = {
            attack = 0,
            wall = 0,
            sun = 0,
            close = 0,
            urgent = 0,
            min_x = 99999,
        }
    end
    for _, plant in ipairs(plants) do
        local key = plant.col .. "," .. plant.row
        ctx.taken[key] = plant
        ctx.by_type[plant.seed_type] = (ctx.by_type[plant.seed_type] or 0) + 1
        local row = ctx.rows[plant.row]
        if row then
            if plant.seed_type == S.WALLNUT or plant.seed_type == S.TALLNUT then
                row.wall = row.wall + 1
            end
            if plant.seed_type == S.SUNFLOWER or plant.seed_type == S.SUNSHROOM
                or plant.seed_type == S.TWINSUNFLOWER then
                row.sun = row.sun + 1
            end
            for _, shooter in ipairs(SHOOTERS) do
                if plant.seed_type == shooter then
                    row.attack = row.attack + 1
                    break
                end
            end
        end
    end
    for _, zombie in ipairs(zombies) do
        local row = ctx.rows[zombie.row]
        if row then
            local x = zombie.x or 9999
            if x < row.min_x then
                row.min_x = x
            end
            if x < 360 then
                row.close = row.close + 1
            end
            if x < 230 then
                row.urgent = row.urgent + 1
            end
        end
    end
    return ctx
end

local function plant_count(ctx, seeds)
    local total = 0
    for _, seed in ipairs(seeds) do
        total = total + (ctx.by_type[seed] or 0)
    end
    return total
end

local function try_economy(ctx)
    local total_sun_plants = plant_count(ctx, SUN_PLANTS)
    local target = 8
    if total_sun_plants >= target then
        return false
    end

    local sun_priority = { S.SUNFLOWER, S.SUNSHROOM }
    local land_rows = { 0, 1, 2, 3, 4, 5 }
    if ctx.background == 2 or ctx.background == 3 then
        land_rows = { 0, 1, 4, 5 }
    end
    for _, col in ipairs(SUN_COLS) do
        for _, row in ipairs(land_rows) do
            for _, seed in ipairs(sun_priority) do
                if try_seed(ctx, seed, col, row) then
                    return true
                end
            end
        end
    end
    return false
end

local function try_instant_at(ctx, row, col, urgent, close)
    local order = INSTANT_PRIORITY
    if urgent == 0 and close < 3 then
        order = { S.SQUASH, S.CHERRYBOMB, S.JALAPENO, S.ICESHROOM, S.DOOMSHROOM }
    end
    local columns = { col, col - 1, col + 1, col - 2, 2, 3, 4, 5, 6 }
    for _, seed in ipairs(order) do
        for _, c in ipairs(columns) do
            if c >= 0 and c <= MAX_COLUMN and try_seed(ctx, seed, c, row) then
                log("emergency %s on row %d (urgent=%d close=%d)", seed_name(seed), row, urgent, close)
                return true
            end
        end
    end
    return false
end

local function try_emergency(ctx)
    for row = 0, MAX_ROW do
        local info = ctx.rows[row]
        if info.urgent > 0 or info.close >= 3 then
            local col = math.floor((info.min_x - 40) / 80)
            if col < 0 then col = 0 end
            if col > MAX_COLUMN then col = MAX_COLUMN end
            if try_instant_at(ctx, row, col, info.urgent, info.close) then
                return true
            end
        end
    end
    return false
end

local function find_least_defended_row(ctx, target)
    local best_row = nil
    local best_attack = target
    for row = 0, MAX_ROW do
        local count = ctx.rows[row].attack
        if count < best_attack then
            best_attack = count
            best_row = row
        end
    end
    return best_row
end

local function try_shooters(ctx, target)
    local row = find_least_defended_row(ctx, target)
    if row == nil then
        return false
    end
    for _, col in ipairs(SHOOTER_COLS) do
        for _, seed in ipairs(SHOOTERS) do
            if try_seed(ctx, seed, col, row) then
                return true
            end
        end
    end
    return false
end

local function try_walls(ctx)
    local best_row = nil
    local best_attack = 0
    for row = 0, MAX_ROW do
        local info = ctx.rows[row]
        if info.wall == 0 and info.attack > best_attack then
            best_attack = info.attack
            best_row = row
        end
    end
    if best_row == nil then
        return false
    end
    for _, seed in ipairs({ S.WALLNUT, S.TALLNUT }) do
        if try_seed(ctx, seed, WALL_COL, best_row) then
            return true
        end
    end
    return false
end

local function try_upgrades(ctx)
    for _, upgrade in ipairs(UPGRADES) do
        local packet = find_ready_packet(ctx, upgrade.to)
        if packet ~= nil then
            for _, plant in ipairs(ctx.plants) do
                if plant.seed_type == upgrade.from then
                    local ok_can, _ = pvz.can_plant(upgrade.to, plant.col, plant.row)
                    if ok_can then
                        local ok_used = use_packet(ctx, upgrade.to, packet, plant.col, plant.row)
                        if ok_used then
                            return true
                        end
                    end
                end
            end
        end
    end
    return false
end

local function try_pumpkins(ctx)
    local packet = find_ready_packet(ctx, S.PUMPKINSHELL)
    if packet == nil then
        return false
    end
    for _, plant in ipairs(ctx.plants) do
        if plant.seed_type ~= S.FLOWERPOT and plant.seed_type ~= S.LILYPAD
            and plant.seed_type ~= S.PUMPKINSHELL and plant.col >= 2 then
            local ok_can, _ = pvz.can_plant(S.PUMPKINSHELL, plant.col, plant.row)
            if ok_can then
                return use_packet(ctx, S.PUMPKINSHELL, packet, plant.col, plant.row)
            end
        end
    end
    return false
end

function on_load()
    log("loaded")
end

function on_unload()
    log("unloaded")
end

local function current_phase()
    local app = pvz.app()
    if app == nil then
        return "other"
    end
    if app.phase ~= nil then
        return app.phase
    end
    if app.choosing_seeds then
        return "chooser"
    end
    local board = pvz.board()
    if app.game_scene == SCENE_PLAYING and board ~= nil then
        return board.level_complete and "ended" or "playing"
    end
    return "other"
end

function on_tick()
    local app = pvz.app()
    if app == nil then
        state.board_info = nil
        llm_tick()
        return
    end
    local board = pvz.board()
    if board == nil then
        state.board_info = nil
        llm_tick()
        return
    end
    state.board_info = {
        level = board.level,
        background = board.background,
        sun = board.sun,
        wave = board.current_wave,
        waves = board.num_waves,
        plants = board.plant_count,
        zombies = board.zombie_count,
        paused = board.paused,
        level_complete = board.level_complete,
    }
    if state.enabled and not board.paused and not board.level_complete then
        pvz.collect_drops()
    end

    llm_tick()
end

function ui_layout()
    local items = {}
    local board = state.board_info
    if board == nil then
        items[#items + 1] = { type = "text", text = "Waiting for a playing board..." }
    else
        items[#items + 1] = { type = "text", text = string.format("Level %d   Wave %d/%d", board.level, board.wave, board.waves) }
        items[#items + 1] = { type = "text", text = string.format("Sun %d   Plants %d   Zombies %d", board.sun, board.plants, board.zombies) }
        if board.paused then
            items[#items + 1] = { type = "text", text = "Game paused" }
        elseif board.level_complete then
            items[#items + 1] = { type = "text", text = "Level complete" }
        else
            items[#items + 1] = { type = "text", text = "Playing" }
        end
    end

    items[#items + 1] = { type = "separator" }
    items[#items + 1] = { type = "text", text = "Cloud LLM (OpenAI-compatible)" }
    items[#items + 1] = { type = "input", id = "llm_url", label = "Base URL", value = state.llm_url }
    items[#items + 1] = { type = "input", id = "llm_model", label = "Model", value = state.llm_model }
    items[#items + 1] = { type = "input", id = "llm_api_key", label = "API key", value = state.llm_api_key, password = true }
    items[#items + 1] = { type = "separator" }
    items[#items + 1] = {
        type = "checkbox",
        id = "enabled",
        label = "Autoplay enabled",
        value = state.enabled,
    }
    items[#items + 1] = { type = "separator" }
    items[#items + 1] = {
        type = "log",
        id = "autoplay_log",
        lines = state.logs,
    }
    return items
end

function on_ui_event(id, value)
    if id == "enabled" then
        state.enabled = value == true
        state.llm_next_at = 0
        state.llm_phase_log = nil
        if state.enabled then
            state.warned.llm_config = nil
            state.llm_last_result = nil
        end
        log("autoplay %s", state.enabled and "enabled" or "disabled")
    elseif id == "llm_url" then
        state.llm_url = value
        state.llm_next_at = 0
        state.warned.llm_config = nil
        save_llm_config()
    elseif id == "llm_model" then
        state.llm_model = value
        state.llm_next_at = 0
        state.warned.llm_config = nil
        save_llm_config()
    elseif id == "llm_api_key" then
        state.llm_api_key = value
        state.llm_next_at = 0
        state.warned.llm_config = nil
        save_llm_config()
    end
end

local GRID_TYPE = { "void", "grass", "dirt", "pool", "high" }

function build_llm_state()
    local app = pvz.app()
    local board = pvz.board()
    local phase = current_phase()

    local lines = {}
    lines[#lines + 1] = string.format("H|phase=%s|scene=%s|mode=%s|enabled=%s|dialog=%d",
        phase, tostring(app and app.game_scene or -1), tostring(app and app.game_mode or -1),
        state.enabled and "1" or "0", app and app.dialog_count or 0)
    if board ~= nil then
        lines[#lines + 1] = string.format(
            "B|level=%d|bg=%d|sun=%d|wave=%d/%d|spawned=%d|survival=%d|paused=%d|done=%d"
                .. "|rows=%d|night=%d|pool=%d|fog=%d|roof=%d|graves=%d|conveyor=%d"
                .. "|zombies_on_screen=%d|gargantuars=%d|mowers=%d"
                .. "|wave_cd=%d|huge_cd=%d|sun_cd=%d",
            board.level, board.background, board.sun, board.current_wave, board.num_waves,
            board.total_spawned_waves, board.survival_stage, board.paused and 1 or 0,
            board.level_complete and 1 or 0, board.row_count, board.is_night and 1 or 0,
            board.has_pool and 1 or 0, board.has_fog and 1 or 0, board.has_roof and 1 or 0,
            board.has_gravestones and 1 or 0, board.has_conveyor and 1 or 0,
            board.zombies_on_screen, board.gargantuar_count, board.untriggered_mowers,
            board.zombie_countdown, board.huge_wave_countdown, board.sun_countdown)
        for aSlot = 0, pvz.seed_packet_count() - 1 do
            local packet = pvz.seed_packet(aSlot)
            if packet == nil then
                break
            end
            lines[#lines + 1] = string.format("C|slot=%d|seed=%s|cost=%d|cd=%d/%d|active=%d",
                packet.slot, seed_name(packet.seed_type), packet.cost, packet.refresh_counter,
                packet.refresh_time, packet.active and 1 or 0)
        end
        local terrain = pvz.terrain and pvz.terrain() or {}
        for aRow = 1, #terrain do
            local aCells = {}
            for aCol = 1, #terrain[aRow] do
                aCells[#aCells + 1] = GRID_TYPE[terrain[aRow][aCol]] or "?"
            end
            lines[#lines + 1] = string.format("G|row=%d|%s", aRow - 1, table.concat(aCells, ","))
        end
        for _, plant in ipairs(pvz.plants()) do
            lines[#lines + 1] = string.format("P|seed=%s|col=%d|row=%d|hp=%d/%d|state=%d|cd=%d",
                seed_name(plant.seed_type), plant.col, plant.row, plant.health, plant.max_health,
                plant.state, plant.state_countdown)
        end
        for _, zombie in ipairs(pvz.zombies()) do
            lines[#lines + 1] = string.format(
                "Z|type=%d|row=%d|x=%d|body=%d/%d|helm=%d/%d|shield=%d/%d|phase=%d|age=%d"
                    .. "|eating=%d|head=%d|chilled=%d|buttered=%d|height=%d",
                zombie.zombie_type, zombie.row, math.floor(zombie.x + 0.5), zombie.body_health,
                zombie.body_max_health, zombie.helm_health, zombie.helm_health_max,
                zombie.shield_health, zombie.shield_health_max, zombie.phase, zombie.zombie_age,
                zombie.is_eating and 1 or 0, zombie.has_head and 1 or 0, zombie.chilled_counter,
                zombie.buttered_counter, zombie.zombie_height)
        end
    end
    local chooser = pvz.chooser and pvz.chooser()
    if chooser ~= nil then
        lines[#lines + 1] = string.format("CH|need=%d|chosen=%d|busy=%d",
            chooser.need, chooser.chosen, chooser.busy and 1 or 0)
        for _, option in ipairs(chooser.seeds) do
            lines[#lines + 1] = string.format("CS|seed=%s|selected=%d",
                seed_name(option.seed), option.selected and 1 or 0)
        end
    end
    if state.llm_last_result ~= nil then
        lines[#lines + 1] = "R|" .. state.llm_last_result
    end
    return table.concat(lines, "\n")
end

LLM_PROMPT = [[
You play Plants vs. Zombies through a Lua sandbox. Decide one action from the state below.
Return exactly one JSON object and nothing else. No markdown or explanation.
Allowed actions:
{"op":"pick","seed":"SUNFLOWER","selected":true|false}  select/unselect a seed card
{"op":"start"}                                            start the level (all slots selected)
{"op":"plant","slot":0,"col":0,"row":0}                   plant the seed packet in that slot
{"op":"shovel","col":0,"row":0}                           remove the plant at that cell
{"op":"pause","value":true|false}                         pause or resume
{"op":"wait"}                                             do nothing this turn
Use zero-based row/col/slot. Terrain rows: void=none, grass, dirt, pool, high=roof slope.
State is a pipe-delimited compact snapshot. H=phase/resource; B=board; C=card slot with cost,
cooldown and active; G=terrain by row; P=plant; Z=zombie; CH/CS=seed chooser and options.
R=result of your previous action (ok/action or fail/action/reason); check it before repeating.
]]

local JSON_ESCAPE = { ['"'] = '\\"', ['\\'] = '\\\\', ['\b'] = '\\b', ['\f'] = '\\f', ['\n'] = '\\n', ['\r'] = '\\r', ['\t'] = '\\t' }

local function json_quote(value)
    return '"' .. tostring(value):gsub('[%z\1-\31\\"]', function(aChar)
        return JSON_ESCAPE[aChar] or string.format('\\u%04x', string.byte(aChar))
    end) .. '"'
end

local function json_decode(text)
    local pos = 1
    local function skip()
        local _, aStop = string.find(text, '^%s*', pos)
        pos = aStop + 1
    end
    local parse_value
    local function parse_string()
        pos = pos + 1
        local aOut = {}
        while pos <= #text do
            local aChar = string.sub(text, pos, pos)
            if aChar == '"' then
                pos = pos + 1
                return table.concat(aOut)
            elseif aChar == '\\' then
                pos = pos + 1
                local aEsc = string.sub(text, pos, pos)
                pos = pos + 1
                local aMap = { ['"'] = '"', ['\\'] = '\\', ['/'] = '/', b = '\b', f = '\f', n = '\n', r = '\r', t = '\t' }
                if aEsc == 'u' then
                    local aHex = string.sub(text, pos, pos + 3)
                    pos = pos + 4
                    local aCode = tonumber(aHex, 16)
                    if aCode ~= nil and not (aCode >= 0xD800 and aCode <= 0xDFFF) then
                        aOut[#aOut + 1] = utf8.char(aCode)
                    else
                        aOut[#aOut + 1] = '?'
                    end
                elseif aMap[aEsc] ~= nil then
                    aOut[#aOut + 1] = aMap[aEsc]
                else
                    error('bad JSON escape')
                end
            else
                aOut[#aOut + 1] = aChar
                pos = pos + 1
            end
        end
        error('unterminated JSON string')
    end
    local function parse_number()
        local aNumber = string.match(text, '^-?%d+%.?%d*[eE]?[+-]?%d*', pos)
        if aNumber == nil then
            error('bad JSON number')
        end
        pos = pos + #aNumber
        return tonumber(aNumber)
    end
    parse_value = function()
        skip()
        local aChar = string.sub(text, pos, pos)
        if aChar == '"' then
            return parse_string()
        elseif aChar == '{' then
            pos = pos + 1
            local aObject = {}
            skip()
            if string.sub(text, pos, pos) == '}' then
                pos = pos + 1
                return aObject
            end
            while true do
                skip()
                if string.sub(text, pos, pos) ~= '"' then
                    error('expected JSON object key')
                end
                local aKey = parse_string()
                skip()
                if string.sub(text, pos, pos) ~= ':' then
                    error('expected JSON colon')
                end
                pos = pos + 1
                aObject[aKey] = parse_value()
                skip()
                local aSep = string.sub(text, pos, pos)
                pos = pos + 1
                if aSep == '}' then
                    return aObject
                elseif aSep ~= ',' then
                    error('expected JSON comma')
                end
            end
        elseif aChar == '[' then
            pos = pos + 1
            local aArray = {}
            skip()
            if string.sub(text, pos, pos) == ']' then
                pos = pos + 1
                return aArray
            end
            while true do
                aArray[#aArray + 1] = parse_value()
                skip()
                local aSep = string.sub(text, pos, pos)
                pos = pos + 1
                if aSep == ']' then
                    return aArray
                elseif aSep ~= ',' then
                    error('expected JSON array comma')
                end
            end
        elseif string.sub(text, pos, pos + 3) == 'true' then
            pos = pos + 4
            return true
        elseif string.sub(text, pos, pos + 4) == 'false' then
            pos = pos + 5
            return false
        elseif string.sub(text, pos, pos + 3) == 'null' then
            pos = pos + 4
            return nil
        elseif aChar == '-' or string.match(aChar, '%d') then
            return parse_number()
        end
        error('unexpected JSON character')
    end
    skip()
    local aValue = parse_value()
    skip()
    if pos <= #text then
        error('trailing JSON content')
    end
    return aValue
end

local function decode_llm_content(aBody)
    local aParsed, aRoot = pcall(json_decode, aBody)
    if not aParsed then
        return nil, 'invalid HTTP response JSON: ' .. tostring(aRoot)
    end
    local aChoices = type(aRoot) == 'table' and aRoot.choices or nil
    if type(aChoices) ~= 'table' or type(aChoices[1]) ~= 'table' then
        return nil, 'response has no choices'
    end
    local aMessage = aChoices[1].message
    if type(aMessage) ~= 'table' or type(aMessage.content) ~= 'string' then
        return nil, 'response has no message.content'
    end
    local aContent = aMessage.content:gsub('^%s*```[%w_-]*%s*', ''):gsub('%s*```%s*$', '')
    local aFirst = aContent:find('{', 1, true)
    local aLast = aContent:match('.*()}')
    if aFirst ~= nil and aLast ~= nil and aLast >= aFirst then
        aContent = aContent:sub(aFirst, aLast)
    end
    return aContent
end

local function parse_action(aText)
    local aParsed, aResult = pcall(json_decode, aText)
    if not aParsed then
        return nil, tostring(aResult)
    end
    if type(aResult) ~= 'table' then
        return nil, 'action is not an object'
    end
    return aResult
end

local function to_integer(aValue)
    local aNumber = tonumber(aValue)
    if aNumber == nil or aNumber ~= math.floor(aNumber) then
        return nil
    end
    return math.floor(aNumber)
end

local function resolve_seed(aValue)
    if type(aValue) == 'string' then
        local aNamed = S[string.upper(aValue)]
        if aNamed ~= nil then
            return aNamed
        end
    end
    return to_integer(aValue)
end

local function chat_completions_url()
    local aUrl = state.llm_url:gsub('/+$', '')
    if not aUrl:match('/chat/completions$') then
        aUrl = aUrl .. '/chat/completions'
    end
    return aUrl
end

local function build_request_body(aStateText)
    return '{"model":' .. json_quote(state.llm_model)
        .. ',"messages":[{"role":"system","content":' .. json_quote(LLM_PROMPT)
        .. '},{"role":"user","content":' .. json_quote(aStateText)
        .. '}],"stream":false}'
end

local function execute_llm_action(aAction)
    local aOperation = aAction.op
    if aOperation == 'wait' then
        return true, 'wait'
    elseif aOperation == 'pick' or aOperation == 'unpick' then
        local aSeed = resolve_seed(aAction.seed)
        if aSeed == nil then
            return nil, 'invalid seed'
        end
        local aSelected = aOperation == 'pick' and aAction.selected ~= false
        local aOk, aReason = pvz.pick_seed(aSeed, aSelected)
        if not aOk then
            return nil, tostring(aReason)
        end
        return true, string.format("%s %s", aSelected and "pick" or "unpick", seed_name(aSeed))
    elseif aOperation == 'start' then
        local aOk, aReason = pvz.start_level()
        if not aOk then
            return nil, tostring(aReason)
        end
        state.llm_start_pending = true
        state.llm_start_pending_at = (pvz.app() or {}).app_counter or 0
        return true, 'start'
    elseif aOperation == 'plant' then
        local aSlot, aCol, aRow = to_integer(aAction.slot), to_integer(aAction.col), to_integer(aAction.row)
        if aSlot == nil or aCol == nil or aRow == nil then
            return nil, 'missing slot/col/row'
        end
        local aPacket = pvz.seed_packet(aSlot)
        local aSeedName = aPacket ~= nil and seed_name(aPacket.seed_type) or ("slot " .. tostring(aSlot))
        local aOk, aReason = pvz.use_seed(aSlot, aCol, aRow)
        if not aOk then
            return nil, tostring(aReason)
        end
        return true, string.format("plant %s slot=%d col=%d row=%d", aSeedName, aSlot, aCol, aRow)
    elseif aOperation == 'shovel' then
        local aCol, aRow = to_integer(aAction.col), to_integer(aAction.row)
        if aCol == nil or aRow == nil then
            return nil, 'missing col/row'
        end
        local aSeedName = 'plant'
        for _, aPlant in ipairs(pvz.plants()) do
            if aPlant.col == aCol and aPlant.row == aRow then
                aSeedName = seed_name(aPlant.seed_type)
                break
            end
        end
        local aOk, aReason = pvz.shovel(aCol, aRow)
        if not aOk then
            return nil, tostring(aReason)
        end
        return true, string.format("shovel %s col=%d row=%d", aSeedName, aCol, aRow)
    elseif aOperation == 'pause' then
        local aPause = aAction.value == true
        local aOk, aReason = pvz.pause(aPause)
        if not aOk then
            return nil, tostring(aReason)
        end
        state.llm_paused_by_model = aPause
        return true, aPause and 'pause' or 'resume'
    end
    return nil, 'unknown op: ' .. tostring(aOperation)
end

function llm_tick()
    local aCurrentPhase = current_phase()
    if state.enabled and aCurrentPhase ~= state.llm_phase_log then
        log("PHASE %s", aCurrentPhase)
        state.llm_phase_log = aCurrentPhase
    end
    local aResult = pvz.llm_poll()
    if aResult ~= nil then
        local aNow = (pvz.app() or {}).app_counter or 0
        local aPendingPhase = state.llm_pending_phase
        state.llm_pending_phase = nil
        state.llm_next_at = aNow + 150
        if not state.enabled then
        elseif aPendingPhase == nil then
        elseif not aResult.ok then
            local aDetail = short_text(aResult.error, 80)
            if aDetail ~= '' then
                log("FAIL HTTP %s: %s", tostring(aResult.status), aDetail)
            else
                log("FAIL HTTP %s", tostring(aResult.status))
            end
        else
            local aContent, aDecodeError = decode_llm_content(aResult.body)
            if aContent == nil then
                log("FAIL response: %s", short_text(aDecodeError, 100))
            elseif aPendingPhase ~= current_phase() then
                log("SKIP phase changed")
                state.llm_last_result = "fail|stale|phase changed"
            else
                local aAction, aParseError = parse_action(aContent)
                if aAction == nil then
                    log("FAIL action: %s", short_text(aParseError, 100))
                    state.llm_last_result = "fail|parse|" .. short_text(aParseError, 100)
                else
                    local aOk, aInfo = execute_llm_action(aAction)
                    if aOk then
                        local aResultText = aInfo or tostring(aAction.op)
                        if aInfo ~= nil then
                            log("OK %s", aInfo)
                        end
                        state.llm_last_result = "ok|" .. aResultText
                        if aAction.op ~= 'wait' then
                            state.llm_next_at = aNow + 40
                        end
                    else
                        local aReason = short_text(aInfo, 100)
                        log("FAIL %s: %s", tostring(aAction.op), aReason)
                        state.llm_last_result = "fail|" .. tostring(aAction.op) .. "|" .. aReason
                    end
                end
            end
        end
    end

    if not state.enabled then
        return
    end
    local aPhase = current_phase()
    local aBoard = pvz.board()
    local aNow = (pvz.app() or {}).app_counter or 0
    if aPhase ~= 'chooser' then
        state.llm_start_pending = false
    elseif state.llm_start_pending then
        if aNow - (state.llm_start_pending_at or 0) < 200 then
            return
        end
        state.llm_start_pending = false
    end
    if aPhase == 'chooser' then
        local aChooser = pvz.chooser()
        if aChooser == nil or aChooser.busy then
            return
        end
    elseif aPhase == 'playing' then
        if aBoard == nil or aBoard.level_complete then
            return
        end
        if aBoard.paused and not state.llm_paused_by_model then
            return
        end
    else
        return
    end
    if pvz.llm_busy() then
        return
    end

    if aNow < (state.llm_next_at or 0) then
        return
    end
    if state.llm_url == '' or state.llm_model == '' then
        state.llm_next_at = aNow + 150
        warn_once('llm_config', 'Need Base URL + Model')
        return
    end

    local aStateText = build_llm_state()
    local aOk, anError = pvz.llm_start(chat_completions_url(), state.llm_api_key, build_request_body(aStateText))
    if not aOk then
        state.llm_next_at = aNow + 150
        log("FAIL request: %s", short_text(anError, 100))
        return
    end
    state.llm_request_seq = (state.llm_request_seq or 0) + 1
    state.llm_pending_phase = aPhase
    state.llm_last_request_at = aNow
    log("REQ #%d %s %dB", state.llm_request_seq, aPhase, #aStateText)
end
