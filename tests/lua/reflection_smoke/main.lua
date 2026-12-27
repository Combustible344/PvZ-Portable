-- Integration smoke test for the Lua reflection layer.
--
-- Copy this folder into <isolated-savedir>/scripts/ and launch the game with
-- that savedir. Results are written to result.txt next to this script. The
-- test only reads fields, writes Board.mSunMoney back to its current value and
-- invokes two menu methods to reach a live Board. Use a copied profile.

local S = {
    stage = "wait_title",
    lines = {},
}

local function output(line)
    S.lines[#S.lines + 1] = line
    local path = pvz.script_dir .. "/result.txt"
    local file = io.open(path, "w")
    if file then
        file:write(table.concat(S.lines, "\n"), "\n")
        file:close()
    end
    pvz.log("REFLECT_SMOKE " .. line)
end

local function check(name, fn)
    local ok, result = xpcall(fn, debug.traceback)
    if ok then
        output("PASS " .. name)
    else
        output("FAIL " .. name .. " :: " .. tostring(result))
    end
    return ok, result
end

local function waitTicks(ms)
    S.wait = (S.wait or 0) + ms
    return S.wait
end

function on_load()
    output("LOAD api=" .. tostring(pvz.api_version) .. " reflect=" .. tostring(pvz.reflect ~= nil))
end

function on_tick(dt)
    local R = pvz.reflect
    if R == nil then
        return
    end
    local app = R.app()
    if app == nil then
        return
    end

    if S.stage == "wait_title" then
        local title = app.mTitleScreen
        if title == nil or title.mLoadingThreadComplete ~= true then
            return
        end
        check("class_catalog", function()
            local names = R.class_names()
            assert(type(names) == "table" and #names > 100, "class list too small: " .. tostring(names and #names))
            local hasBoard, hasLawnApp = false, false
            for _, name in ipairs(names) do
                if name == "Board" then hasBoard = true end
                if name == "LawnApp" then hasLawnApp = true end
            end
            assert(hasBoard and hasLawnApp, "core classes missing")
            output("INFO classes=" .. tostring(#names))
        end)
        check("class_info_fields_methods", function()
            local boardInfo = R.class_info("Board")
            assert(boardInfo ~= nil, "Board metadata nil")
            local foundSun, foundCount = false, false
            for _, field in ipairs(boardInfo.fields) do
                if field.name == "mSunMoney" and field.type == "int32_t" then foundSun = true end
            end
            for _, method in ipairs(boardInfo.methods) do
                if method.name == "CountZombiesOnScreen" then
                    foundCount = string.find(method.signatures, "int CountZombiesOnScreen()", 1, true) ~= nil
                end
            end
            assert(foundSun, "Board.mSunMoney missing")
            assert(foundCount, "Board.CountZombiesOnScreen missing")
            local appInfo = R.class_info("LawnApp")
            assert(appInfo ~= nil, "LawnApp metadata nil")
            local inheritedWidth, baseFound = false, false
            for _, field in ipairs(appInfo.fields) do
                if field.name == "mWidth" and field.owner == "Sexy::SexyAppBase" then inheritedWidth = true end
            end
            for _, base in ipairs(appInfo.bases) do
                if base == "Sexy::SexyApp" then baseFound = true end
            end
            assert(inheritedWidth, "inherited SexyAppBase.mWidth missing")
            assert(baseFound, "LawnApp base list incorrect")
            assert(R.class_info("NoSuchClass") == nil, "unknown class should be nil")
            output(string.format("INFO board_fields=%d board_methods=%d app_fields=%d app_methods=%d",
                boardInfo.field_count, boardInfo.method_count, appInfo.field_count, appInfo.method_count))
        end)
        check("live_fields_and_cast", function()
            assert(R.class_of(app) == "LawnApp", "app class mismatch")
            assert(R.address(app) ~= 0, "app address is zero")
            assert(app.__class == "LawnApp", "__class mismatch")
            assert(type(app.mWidth) == "number" and app.mWidth > 0, "inherited mWidth unreadable")
            local okWidth, width = R.get(app, "mWidth")
            assert(okWidth and width == app.mWidth, "reflect.get mWidth mismatch")
            local titleObject = app.mTitleScreen
            assert(type(titleObject) == "userdata", "mTitleScreen is not an object handle")
            assert(R.class_of(titleObject) == "TitleScreen", "mTitleScreen class mismatch")
            assert(R.is_instance(titleObject, "Sexy::Widget"), "TitleScreen is not a Sexy::Widget")
            local widget = R.cast(titleObject, "Sexy::Widget")
            assert(widget ~= nil and R.class_of(widget) == "Sexy::Widget", "cast to base failed")
            output("INFO app.mWidth=" .. tostring(app.mWidth))
        end)
        if S.lines[#S.lines] and string.find(S.lines[#S.lines], "^FAIL", 1) then
            return
        end
        local ok, err = pcall(function() title:ButtonDepress(0) end)
        output((ok and "PASS" or "FAIL") .. " call_zero_arg TitleScreen:ButtonDepress(0)" .. (ok and "" or (" :: " .. tostring(err))))
        if ok then
            S.stage = "wait_menu"
            S.wait = 0
        end
    elseif S.stage == "wait_menu" then
        local selector = app.mGameSelector
        if selector == nil then
            if waitTicks(dt) > 20000 then
                output("FAIL menu_timeout")
                S.stage = "done"
            end
            return
        end
        local ok, err = pcall(function() selector:ClickedAdventure() end)
        output((ok and "PASS" or "FAIL") .. " call_zero_arg GameSelector:ClickedAdventure()" .. (ok and "" or (" :: " .. tostring(err))))
        if ok then
            S.stage = "wait_board"
            S.wait = 0
        else
            S.stage = "done"
        end
    elseif S.stage == "wait_board" then
        local board = app.mBoard
        if board == nil then
            if waitTicks(dt) > 20000 then
                output("FAIL board_timeout")
                S.stage = "done"
            end
            return
        end
        check("board_objects_and_containers", function()
            assert(R.class_of(board) == "Board", "board class mismatch")
            assert(R.board() == board, "board() shortcut mismatch")
            assert(type(board.mSunMoney) == "number", "mSunMoney not a number")
            local sun = board.mSunMoney
            board.mSunMoney = sun
            assert(board.mSunMoney == sun, "field assignment did not stick")
            local okSet, setResult = R.set(board, "mSunMoney", sun)
            assert(okSet and setResult == true and board.mSunMoney == sun, "reflect.set failed")
            assert(type(board.mPlants) == "table", "mPlants DataArray not a table")
            assert(type(board.mZombies) == "table", "mZombies DataArray not a table")
            output(string.format("INFO board sun=%d plants=%d zombies=%d", sun, #board.mPlants, #board.mZombies))
            if #board.mPlants > 0 then
                local plant = board.mPlants[1]
                assert(R.class_of(plant) == "Plant", "plant element class mismatch")
                assert(type(plant.mPlantCol) == "number", "plant mPlantCol unreadable")
                output(string.format("INFO plant1 col=%d row=%d hp=%d", plant.mPlantCol, plant.mRow, plant.mPlantHealth))
            end
            local count = board:CountZombiesOnScreen()
            assert(type(count) == "number", "method return is not numeric")
            output("INFO CountZombiesOnScreen=" .. tostring(count))
            assert(board.mApp == app, "mApp equality did not match")
            local okGet, value, err = pcall(R.get, board, "mSunMoney")
            assert(okGet, "reflect.get threw: " .. tostring(value))
            local missingValue, missingErr = R.get(board, "mNoSuchField")
            assert(missingValue == nil and type(missingErr) == "string", "missing field should return nil,error")
        end)
        output("REFLECTION_SMOKE_DONE")
        S.stage = "done"
    end
end
