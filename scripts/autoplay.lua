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
    show_ui = true,
    show_manager = true,
    selected_plugin = 1,
    show_demo = false,
}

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

local function draw_lua_manager()
    if not state.show_manager then
        return
    end

    imgui.SetNextWindowPos(20, 20, ImGuiCond_FirstUseEver)
    imgui.SetNextWindowSize(310, 230, ImGuiCond_FirstUseEver)
    local open, keep_open = imgui.Begin("Lua VM Manager", state.show_manager)
    state.show_manager = keep_open
    if open then
        imgui.Text("Lua 5.4 VM: running")
        imgui.Text(pvz.scripts_dir)
        imgui.Separator()

        local scripts = pvz.list_scripts()
        imgui.Text(string.format("Lua scripts: %d", #scripts))
        if #scripts == 0 then
            imgui.Text("No .lua files found.")
        else
            for i, script in ipairs(scripts) do
                local label = script.name .. (script.active and "  [active]" or "")
                if imgui.Selectable(label, state.selected_plugin == i) then
                    state.selected_plugin = i
                end
            end

            local script = scripts[state.selected_plugin]
            if script ~= nil then
                imgui.Separator()
                imgui.Text(string.format("%s  %d bytes", script.name, script.size))
                imgui.Text(string.format("on_tick: %s   on_imgui: %s",
                    script.has_tick and "yes" or "no",
                    script.has_imgui and "yes" or "no"))
                if script.active and imgui.Button("Reload script") then
                    pvz.reload()
                end
            end
        end
    end
    imgui.End()
end

function on_imgui()
    draw_lua_manager()

    if not state.show_ui then
        return
    end

    imgui.SetNextWindowPos(520, 20, ImGuiCond_FirstUseEver)
    imgui.SetNextWindowSize(250, 170, ImGuiCond_FirstUseEver)
    local open, keep_open = imgui.Begin("PvZ Autoplay", state.show_ui)
    state.show_ui = keep_open
    if open then
        local board = state.board_info
        if board == nil then
            imgui.Text("Waiting for a playing board...")
        else
            imgui.Text(string.format("Level %d   Wave %d/%d", board.level, board.wave, board.waves))
            imgui.Text(string.format("Sun %d   Plants %d   Zombies %d", board.sun, board.plants, board.zombies))
            if board.paused then
                imgui.Text("Game paused")
            elseif board.level_complete then
                imgui.Text("Level complete")
            end
        end

        imgui.Separator()
        local changed, enabled = imgui.Checkbox("Autoplay enabled", state.enabled)
        if changed then
            state.enabled = enabled
        end

        local demo_changed, show_demo = imgui.Checkbox("ImGui demo window", state.show_demo)
        if demo_changed then
            state.show_demo = show_demo
        end

        local manager_changed, show_manager = imgui.Checkbox("Lua VM manager", state.show_manager)
        if manager_changed then
            state.show_manager = show_manager
        end
    end
    imgui.End()

    if state.show_demo then
        -- ShowDemoWindow takes a pointer in C++; the binding returns the updated bool.
        state.show_demo = imgui.ShowDemoWindow(state.show_demo)
    end
end
