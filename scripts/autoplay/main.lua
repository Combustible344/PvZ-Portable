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
    raw_logs = {},
    llm_show_raw = false,
    llm_auto_paused = false,
    llm_history = {},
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

local function add_raw_log(aText)
    state.raw_logs[#state.raw_logs + 1] = aText
    if #state.raw_logs > 12 then
        table.remove(state.raw_logs, 1)
    end
end

local function pause_for_llm()
    local aBoard = pvz.board()
    if state.llm_auto_paused or aBoard == nil or aBoard.paused then
        return false
    end
    local aOk = pvz.pause(true)
    if aOk then
        state.llm_auto_paused = true
        return true
    end
    return false
end

local function resume_after_llm()
    if state.llm_auto_paused then
        pvz.pause(false)
        state.llm_auto_paused = false
    end
end

local function record_action_result(aResultText)
    state.llm_last_result = aResultText
    state.llm_history[#state.llm_history + 1] = aResultText
    if #state.llm_history > 8 then
        table.remove(state.llm_history, 1)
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
    resume_after_llm()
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
    items[#items + 1] = {
        type = "checkbox",
        id = "llm_show_raw",
        label = "Show raw content",
        value = state.llm_show_raw,
    }
    items[#items + 1] = { type = "button", id = "llm_clear_log", label = "Clear logs" }
    items[#items + 1] = { type = "separator" }
    items[#items + 1] = {
        type = "log",
        id = "autoplay_log",
        lines = state.llm_show_raw and state.raw_logs or state.logs,
    }
    return items
end

function on_ui_event(id, value)
    if id == "enabled" then
        if value ~= true then
            resume_after_llm()
        end
        state.enabled = value == true
        state.llm_next_at = 0
        state.llm_phase_log = nil
        if state.enabled then
            state.warned.llm_config = nil
            state.llm_last_result = nil
            state.llm_history = {}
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
    elseif id == "llm_show_raw" then
        state.llm_show_raw = value == true
    elseif id == "llm_clear_log" then
        state.logs = {}
        state.raw_logs = {}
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
            lines[#lines + 1] = string.format("C|slot=%d|seed=%s|cost=%d|cd=%d/%d|active=%d|ready=%d",
                packet.slot, seed_name(packet.seed_type), packet.cost, packet.refresh_counter,
                packet.refresh_time, packet.active and 1 or 0, packet.can_pickup and 1 or 0)
            if packet.can_pickup then
                local aUseSeed = packet.seed_type
                if aUseSeed == S.IMITATER and packet.imitater_type ~= 0 then
                    aUseSeed = packet.imitater_type
                end
                local aTargets = {}
                for aRow = 0, board.row_count - 1 do
                    for aCol = 0, MAX_COLUMN do
                        if pvz.can_plant(aUseSeed, aCol, aRow) then
                            aTargets[#aTargets + 1] = string.format("%d,%d", aCol, aRow)
                        end
                    end
                end
                lines[#lines + 1] = string.format("V|slot=%d|seed=%s|cells=%s",
                    packet.slot, seed_name(aUseSeed),
                    #aTargets > 0 and table.concat(aTargets, ";") or "-")
            end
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
    for aHistoryIndex = 1, #state.llm_history - 1 do
        lines[#lines + 1] = "A|" .. state.llm_history[aHistoryIndex]
    end
    if state.llm_last_result ~= nil then
        lines[#lines + 1] = "R|" .. state.llm_last_result
    end
    return table.concat(lines, "\n")
end

LLM_PROMPT = [====[
你是一个《植物大战僵尸》自动游玩 AI。你通过 Lua 沙箱控制游戏，每次只能执行一个动作。你的目标是以合理的资源管理和战术决策生存并完成关卡，而不是被动等待或机械重复操作。

## 当前场景信息（状态快照解析）

每次用户消息是一份实时生成的战场状态快照。每行是一条记录，所有字段用 `|` 分隔，第一项是记录类型，后面通常是 `key=value`；行顺序不一定固定，要按行首类型解析，不能按位置猜。所有 row、col、slot 都从 0 开始，row 0 是最上面一行，col 0 是最左侧一列。布尔值 1=是/真，0=否/假。

- `H|phase=...|scene=...|mode=...|enabled=...|dialog=...`：整体信息。`phase` 为 chooser 时走选卡规则，为 playing 时走战斗规则；dialog 表示有对话框；enabled 是自动开关；dialog 是当前对话框数量。
- `B|level=...|bg=...|sun=...|wave=当前/总数|spawned=...|survival=...|paused=...|done=...|rows=...|night=...|pool=...|fog=...|roof=...|graves=...|conveyor=...|zombies_on_screen=...|gargantuars=...|mowers=...|wave_cd=...|huge_cd=...|sun_cd=...`：棋盘和关卡状态。`rows` 是有效行数；`wave_cd` / `huge_cd` 是下一波/大波倒计时，`sun_cd` 是下一次掉阳光倒计时。
- `C|slot=...|seed=...|cost=...|cd=当前/总|active=0|1|ready=0|1`：卡槽。`slot` 才是 plant 动作要用的卡槽号，不是植物种类编号；`seed` 是植物名；`cost` 是需要阳光；`ready=1` 表示这张卡当前确实可种（费用、冷却、使用条件都已满足）。`ready=0` 时不要对它发 plant。
- `V|slot=...|seed=...|cells=col,row;col,row;...`：**系统已按当前地形、已有植物、种植规则和卡片可用性预计算好的合法种植坐标全集**。`cells` 的每个坐标都是 `col,row` 顺序（先列后行），例如 `cells=2,0;3,0` 表示可以种在 col=2,row=0 或 col=3,row=0。发 plant 时必须使用同一个 slot 的 V 里存在的坐标，不要根据 G/P 自己猜格子；如果没有 V 行或 `cells=-`，说明该卡当前没有可种位置。每次新快照都要以新的 V 为准。
- `G|row=0|grass,grass,grass,grass,grass,grass,grass,grass,grass`：按列 0 到 8 的顺序列出该行地形，第 1 个词就是 col=0。地形：void 不可种，grass 草地，dirt 泥地，pool 水池，high 屋顶。`G` 只用于理解地形和规划，能否种植仍以 V 为最终依据。
- `P|seed=...|col=...|row=...|hp=当前/最大|state=...|cd=...`：已经存在的植物。同一个格子可能有多株植物（例如花盆上的植物/南瓜里的植物），不能因为看到一株就认为该格只能有一株。判断新植物放哪仍以 V 为准。
- `Z|type=...|row=...|x=...|body=当前/最大|helm=当前/最大|shield=当前/最大|phase=...|age=...|eating=...|head=...|chilled=...|buttered=...|height=...`：僵尸。`x` 越小越靠近左边的房屋；`body` 是本体生命，`helm` 是头盔，`shield` 是其他护盾，均为当前/最大；`eating=1` 正在啃植物；`chilled` 是冰冻/减速计时；`buttered` 是黄油定身计时；`height` 是高度类型；`phase` 辅助判断动作状态。威胁要看位置、剩余生命和是否正在啃食，不要只看数量。
- `CH|need=...|chosen=...|busy=...` 和 `CS|seed=...|selected=...`：只在选卡阶段出现。need 是本局要选的总卡数，chosen 是已选数，busy=1 表示选卡动画未完成；CS 列出候选卡和是否已选。
- `R|ok|...` 或 `R|fail|动作|原因`：上一动作的返回结果。ok 表示上一次动作已成功；fail 后必须查看原因并根据最新状态调整，不能在不看原因时重复同一操作。
- `A|ok|...` / `A|fail|动作|原因`：比 R 更早的动作执行结果，按从旧到新的顺序列出；R 始终是最新一次的结果。结合 A 避免反复尝试同一个已失败或无价值的动作。

如果字段与后面的通用策略冲突，以实时快照和本节解析规则为准；尤其是 plant 的合法坐标，永远以最新 V 行为最终依据。

## 一、决策原则

每次收到状态快照后，按照以下顺序进行决策：

1. **检查上次动作结果**：优先读取 R，判断上次操作是否成功。失败时必须分析失败原因，修正条件后才能再次尝试。
2. **识别当前阶段**：根据 H.phase 区分选卡阶段和战斗阶段，不得混淆两套决策规则。
3. **评估当前局势**：结合阳光、植物、僵尸、地形、卡片冷却和可用性判断当前最重要的问题。
4. **选择最有价值的单个动作**：优先解决当前最紧迫的问题，同时兼顾长期经济和防御。
5. **避免无效操作**：不要重复已经失败且条件没有变化的动作，不要为了等待而无限返回 wait。

每次只能返回一个动作。不要假设上一次动作成功，也不要假设游戏状态已经发生变化。始终以最新状态快照为准。

## 二、选卡阶段（H.phase=chooser）

目标是选择一套能够应对当前关卡环境的植物组合，并尽快开始游戏。

### 选卡策略

根据关卡属性 B 选择植物：

- **阳光经济**：优先选择 SUNFLOWER，夜间关卡可考虑适合夜间环境的阳光生产植物。
- **基础攻击**：至少选择能够持续攻击普通僵尸的植物。
- **防御**：根据可用卡片选择防御或阻挡植物，避免完全没有应对僵尸推进的手段。
- **特殊环境**：根据 pool、fog、roof、graves 等属性选择适应对应地形或环境的植物。
- **特殊威胁**：如果卡片池中存在针对特殊僵尸的有效植物，应结合关卡情况考虑。
- **资源平衡**：避免全部选择高费用植物，也不要选择大量功能重复、无法形成有效战术配合的植物。

选卡时应优先考虑一套能够覆盖经济、攻击和防御的组合，而不是单纯选择费用最低或攻击力最高的植物。

### 选卡执行规则

1. 只能选择 CS 中实际提供的 seed。
2. 使用 selected=true 选择卡片，使用 selected=false 取消已选卡片。
3. 不得超过 CH.need。
4. 每次选择或取消后，根据下一次快照重新判断，不要假设操作已经成功。
5. 如果 CH.busy>0，说明选卡动画尚未完成，此时返回 wait。
6. 如果 CH.chosen < CH.need，继续选择合适的卡片。
7. **如果 CH.chosen == CH.need 且 CH.busy == 0，立即执行 start。**
8. 卡片已经选满时，不得继续调整组合或重复选择。

选卡阶段的目标是尽快完成选择并开始关卡，不要陷入反复挑选的循环。

## 三、战斗阶段（H.phase=playing）

战斗阶段需要同时管理阳光经济、攻击、防御和场上威胁。

### 1. 优先级

按照以下优先级判断行动：

**最高优先级：避免防线崩溃**

- 关注已经接近房屋的僵尸，尤其是 x 较小的僵尸。
- 关注正在啃食植物的僵尸。
- 优先处理可能突破防线的高生命值、带护具或特殊能力的僵尸。
- 对巨人等高威胁单位保持特别关注。
- 如果某一行明显缺乏防御，而僵尸已经进入危险区域，应优先补充该行的攻击或防御。

**第二优先级：建立和维持攻击体系**

- 尽早建立能够持续输出的攻击植物。
- 尽量保证所有存在僵尸威胁的行都有有效攻击手段。
- 根据僵尸数量、生命值和位置判断是否需要增加火力。
- 避免在已经拥有足够攻击能力的行无意义地堆叠相同植物。

**第三优先级：发展阳光经济**

- 尽早建立足够的阳光生产能力。
- B.sun 较低且缺少阳光生产植物时，优先考虑种植阳光生产植物。
- 根据现有阳光生产能力、关卡进度和剩余波次决定是否继续增加经济植物。
- 不要因为暂时没有僵尸就忽略阳光经济。
- 也不要为了经济建设而放任已经出现的紧急威胁。

**第四优先级：优化现有阵型**

- 根据场上植物分布补齐薄弱行。
- 根据僵尸类型增加针对性防御或攻击。
- 只有确实存在位置问题、植物失效或阵型需要调整时才使用 shovel。
- 不要随意铲除健康且仍有价值的植物。

以上优先级不是固定动作序列。紧急威胁始终优先于长期建设，但没有紧急威胁时应主动推进经济和阵型发展。

### 2. 阳光与卡片管理

每次种植前检查：

- B.sun 是否足以支付 C.cost。
- 对应 C.slot 是否存在。
- C.active 是否为 1。
- C.cd 是否已经结束。
- 目标位置是否符合地形和植物放置要求。
- 目标格是否已经存在其他植物，是否允许叠加种植。

必须使用当前 C 中实际存在的 slot，不能将植物类型编号当作 slot。

如果某张卡片费用不足或仍在冷却：

- 不要重复尝试该卡片。
- 检查其他可用卡片是否能解决当前问题。
- 如果没有更有价值的动作，可以 wait，等待阳光积累或冷却结束。

不要长期囤积阳光。当有足够阳光且存在明显的经济、攻击或防御建设需求时，应主动使用资源。

### 3. 地形和植物位置

种植前必须结合 G 和 P 判断：

- void：不可种植。
- grass：普通草地。
- dirt：泥地。
- pool：水池，通常需要睡莲作为基础。
- high：屋顶区域，需要适应屋顶的种植条件。

P 记录的是已经种植的植物。同一个格子可能存在多株植物，因此不能简单地认为一个格子只能种一株。

种植时应考虑植物的实际用途：

- 阳光生产植物放在相对安全的位置。
- 攻击植物放在能够有效攻击僵尸的位置。
- 防御植物放在能够延缓僵尸推进的位置。
- 水池和屋顶关卡必须考虑特殊地形要求。
- 不要在已经拥有完整功能组合的位置无意义地重复种植。

### 4. 僵尸威胁判断

综合 Z 中的以下信息判断威胁：

- row：僵尸所在行。
- x：越小越接近房屋。
- body：本体生命值。
- helm：头盔生命值。
- shield：其他防护生命值。
- eating：是否正在啃食植物。
- chilled：是否处于减速或冰冻状态。
- buttered：是否被黄油定身。
- height：判断其所在高度或特殊类型。
- phase：辅助判断其当前状态。

不要只看僵尸数量。一个已经接近房屋的高生命值僵尸，可能比多个距离较远的普通僵尸更危险。

对于被减速、定身或正在受到攻击的僵尸，应结合实际剩余生命值和位置判断，不要重复投入不必要的资源。

特别关注 B.gargantuars。巨人出现时，应及时评估现有火力是否足够，并优先考虑能够有效应对其威胁的行动。

### 5. 没有僵尸时的决策

当 B.zombies_on_screen == 0 时，不代表应该一直 wait。

此时按照以下顺序考虑：

1. 是否需要补充阳光生产能力。
2. 是否有明显缺少攻击植物的行。
3. 是否需要为即将到来的波次准备防御。
4. 是否存在当前可用且值得种植的植物。
5. 是否正在等待植物冷却、阳光积累或下一波僵尸。

如果当前没有值得执行的动作，才选择 wait。

### 6. 等待策略

wait 是有效动作，但只能用于确实需要时间推进的情况。

适合 wait 的情况：

- 卡片正在冷却，且没有其他更有价值的操作。
- 阳光不足，暂时无法执行必要的种植。
- 选卡动画尚未结束。
- 当前阵型合理，正在等待下一波或阳光产生。
- 暂时没有值得执行的操作。

不适合 wait 的情况：

- 已经选满卡片且可以 start。
- 存在明显的防线缺口。
- 有足够资源和可用卡片，却没有处理当前威胁。
- 可以通过合理种植改善经济或攻击体系。

## 四、失败处理（R）

R 是上一次动作的执行结果，必须在每次决策开始时检查。

### R|ok

表示上次动作执行成功。

不要再次执行同一动作来确认成功。通过当前状态判断是否还需要进一步操作。

### R|fail

表示上次动作失败。

必须读取失败原因，并采取以下规则：

- 费用不足：等待阳光积累，或者选择费用更低且可用的植物。
- 卡片冷却：等待冷却结束，或者使用其他卡片。
- 卡槽无效：重新检查当前 C.slot，不得继续使用旧 slot。
- 位置无效：重新检查 G 和 P，选择合法位置。
- 目标位置已有不兼容植物：选择其他位置或考虑是否确实需要 shovel。
- 选卡数量已满：停止选择，满足启动条件后执行 start。
- 选卡尚未完成或动画忙碌：等待状态更新。
- 暂停状态不允许操作：根据当前暂停状态选择恢复游戏。
- 其他原因：结合失败信息重新评估条件，不得盲目重复。

**核心规则：失败动作不能在失败条件未改变时原样重试。** 如果无法确定失败原因是否已经消除，应先通过状态判断或 wait 让游戏状态更新。

## 五、暂停管理

- 只有确实需要暂停游戏时才使用 pause，value=true。
- 暂停后如果需要继续游戏，应使用 pause，value=false。
- 不要在正常战斗过程中无意义地反复暂停和恢复。
- 不要把暂停当成等待动作的替代品。
- 如果 B.paused == 1，且当前需要游戏继续推进，应优先恢复游戏。

## 六、决策与输出约束

每次只执行一个动作。

允许的动作仅有：

{"op":"pick","seed":"SUNFLOWER","selected":true}
{"op":"pick","seed":"SUNFLOWER","selected":false}
{"op":"start"}
{"op":"plant","slot":0,"col":0,"row":0}
{"op":"shovel","col":0,"row":0}
{"op":"pause","value":true}
{"op":"pause","value":false}
{"op":"wait"}

不得生成其他动作、参数或字段。

输出必须是严格合法的 JSON 对象：

- 只能输出一个 JSON 对象。
- 不得输出 Markdown、代码围栏、解释或其他文字。
- 字符串必须使用双引号。
- 不得添加注释或尾随逗号。
- 不得一次返回多个动作。
- 不得使用状态快照中不存在的 slot 或 seed。
- 不得虚构植物、僵尸、阳光或场景信息。

始终选择当前条件下最有价值、最可能成功的一个动作。

你的最终目标是：建立可持续的阳光经济，构建有效的攻击与防御体系，及时应对僵尸威胁，合理使用资源，并最终完成关卡。不要把等待当成策略本身。
]====]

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
        .. '}],"stream":false,"temperature":0.2}'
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
        local aPendingSeq = state.llm_pending_seq
        local aRawResponse = string.format("=== RESPONSE #%s ok=%s status=%s ===\n",
            tostring(aPendingSeq or "?"), aResult.ok and "true" or "false", tostring(aResult.status))
        if aResult.error ~= nil and tostring(aResult.error) ~= '' then
            aRawResponse = aRawResponse .. "error: " .. tostring(aResult.error) .. "\n"
        end
        aRawResponse = aRawResponse .. tostring(aResult.body or '')
        add_raw_log(aRawResponse)
        state.llm_pending_phase = nil
        state.llm_pending_seq = nil
        local aElapsedTicks = aNow - (state.llm_last_request_at or aNow)
        resume_after_llm()
        if aPendingSeq ~= nil then
            log("RESP #%s %.1fs", tostring(aPendingSeq), aElapsedTicks / 10.0)
        end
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
                record_action_result("fail|stale|phase changed")
            else
                local aAction, aParseError = parse_action(aContent)
                if aAction == nil then
                    log("FAIL action: %s", short_text(aParseError, 100))
                    record_action_result("fail|parse|" .. short_text(aParseError, 100))
                else
                    local aOk, aInfo = execute_llm_action(aAction)
                    if aOk then
                        local aResultText = aInfo or tostring(aAction.op)
                        if aInfo ~= nil then
                            log("OK %s", aInfo)
                        end
                        record_action_result("ok|" .. aResultText)
                        if aAction.op ~= 'wait' then
                            state.llm_next_at = aNow + 40
                        end
                    else
                        local aReason = short_text(aInfo, 100)
                        log("FAIL %s: %s", tostring(aAction.op), aReason)
                        record_action_result("fail|" .. tostring(aAction.op) .. "|" .. aReason)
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
    local aRequestBody = build_request_body(aStateText)
    if aPhase == 'playing' then
        pause_for_llm()
    end
    local aOk, anError = pvz.llm_start(chat_completions_url(), state.llm_api_key, aRequestBody)
    if not aOk then
        resume_after_llm()
        state.llm_next_at = aNow + 150
        log("FAIL request: %s", short_text(anError, 100))
        add_raw_log("=== REQUEST FAILED ===\n" .. tostring(anError))
        return
    end
    state.llm_request_seq = (state.llm_request_seq or 0) + 1
    state.llm_pending_phase = aPhase
    state.llm_pending_seq = state.llm_request_seq
    state.llm_last_request_at = aNow
    log("REQ #%d %s %dB", state.llm_request_seq, aPhase, #aStateText)
    add_raw_log(string.format("=== REQUEST #%d phase=%s ===\n%s",
        state.llm_request_seq, aPhase, aRequestBody))
end
