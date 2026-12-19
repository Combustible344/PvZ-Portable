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
    enabled = true,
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
        local aKey, aValue = aLine:match("^(%w+)=(.*)$")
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
    pvz.log("[autoplay] " .. string.format(fmt, ...))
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
    log("loaded: waiting for a normal playing board; ImGui panel is on")
end

function on_unload()
    log("unloaded")
end

function on_tick()
    local app = pvz.app()
    if app == nil or app.game_scene ~= 3 then
        state.board_info = nil
        return
    end
    local board = pvz.board()
    if board == nil then
        state.board_info = nil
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
    if board.paused or board.level_complete or not state.enabled then
        return
    end

    -- The user may still be on the seed chooser/intro/Game Over screen. Only
    -- act on a normal, unpaused SCENE_PLAYING board.
    pvz.collect_drops()
    local plants = pvz.plants()
    local zombies = pvz.zombies()
    local ctx = build_context(board, plants, zombies)
    ctx.plants = plants

    local board_key = tostring(board.board_handle)
    if state.last_board ~= board_key then
        state.last_board = board_key
        state.warned = {}
        log("board %s level=%d background=%d wave=%d/%d",
            board_key, board.level, board.background, board.current_wave, board.num_waves)
    end

    if try_emergency(ctx) then return end
    if try_economy(ctx) then return end
    if try_shooters(ctx, 1) then return end
    if try_walls(ctx) then return end
    if try_shooters(ctx, 3) then return end
    if try_upgrades(ctx) then return end
    if try_shooters(ctx, 4) then return end
    if try_pumpkins(ctx) then return end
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
    return items
end

function on_ui_event(id, value)
    if id == "enabled" then
        state.enabled = value == true
    elseif id == "llm_url" then
        state.llm_url = value
        save_llm_config()
    elseif id == "llm_model" then
        state.llm_model = value
        save_llm_config()
    elseif id == "llm_api_key" then
        state.llm_api_key = value
        save_llm_config()
    end
end

local GRID_TYPE = { "void", "grass", "dirt", "pool", "high" }

function build_llm_state()
    local app = pvz.app()
    local board = pvz.board()
    local phase = "other"
    if app ~= nil and app.choosing_seeds then
        phase = "chooser"
    elseif app ~= nil and app.game_scene == SCENE_PLAYING and board ~= nil then
        phase = board.level_complete and "ended" or "playing"
    end

    local lines = {}
    lines[#lines + 1] = string.format("H|phase=%s|scene=%s|mode=%s|enabled=%s",
        phase, tostring(app and app.game_scene or -1), tostring(app and app.game_mode or -1),
        state.enabled and "1" or "0")
    if board ~= nil then
        lines[#lines + 1] = string.format(
            "B|level=%d|bg=%d|sun=%d|wave=%d/%d|spawned=%d|survival=%d|paused=%d|done=%d",
            board.level, board.background, board.sun, board.current_wave, board.num_waves,
            board.total_spawned_waves, board.survival_stage, board.paused and 1 or 0,
            board.level_complete and 1 or 0)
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
                "Z|type=%d|row=%d|x=%d|body=%d|helm=%d|shield=%d|phase=%d|age=%d",
                zombie.zombie_type, zombie.row, math.floor(zombie.x + 0.5), zombie.body_health,
                zombie.helm_health, zombie.shield_health, zombie.phase, zombie.zombie_age)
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
]]
