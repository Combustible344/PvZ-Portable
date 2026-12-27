-- LLM-generated wisdom for the Tree of Wisdom.
-- Exactly one request is made for each new tree speech.

local state = {
    enabled = true,
    logs = {},
    url = "https://api.openai.com/v1",
    model = "",
    api_key = "",
    pending = false,
    request_serial = 0,
    pending_talk_index = nil,
    speech_subscription = nil,
    awaiting_live = false,
    override_active = false,
    hold_active = false,
    tree_mode = false,
    tree_size = 0,
    tree_speaking = false,
}

local MAX_QUOTE_LENGTH = 140

local function log(fmt, ...)
    local aText = string.format(fmt, ...)
    pvz.log("[wisdom] " .. aText)
    state.logs[#state.logs + 1] = aText
    if #state.logs > 60 then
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

local function trim(value)
    return (tostring(value or ''):gsub('^%s+', ''):gsub('%s+$', ''))
end

local function load_config_file(aPath)
    local aFile = io.open(aPath, 'r')
    if aFile == nil then
        return false
    end
    for aLine in aFile:lines() do
        aLine = aLine:gsub('\r$', '')
        local aKey, aValue = aLine:match('^([%w_]+)=(.*)$')
        if aValue ~= nil then
            aValue = aValue:match('^%s*(.-)%s*$')
        end
        if aKey == 'url' then
            state.url = aValue
        elseif aKey == 'model' then
            state.model = aValue
        elseif aKey == 'api_key' then
            state.api_key = aValue
        end
    end
    aFile:close()
    return true
end

local function load_config()
    if not load_config_file(pvz.script_dir .. '/llm_config.txt') then
        load_config_file(pvz.scripts_dir .. '/autoplay/llm_config.txt')
    end
end

local function save_config()
    local aFile = io.open(pvz.script_dir .. '/llm_config.txt', 'w')
    if aFile == nil then
        pvz.log('[wisdom] cannot write llm_config.txt')
        return
    end
    aFile:write('url=' .. state.url .. '\n')
    aFile:write('model=' .. state.model .. '\n')
    aFile:write('api_key=' .. state.api_key .. '\n')
    aFile:close()
end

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


local SYSTEM_PROMPT = [[
You are the voice of the Tree of Wisdom. The old tree has stopped giving gameplay hints and now speaks short, original, genuinely wise aphorisms about human life: attention, time, courage, doubt, friendship, loss, patience, ambition, and how to live. Be humane, unsentimental, concrete, and surprising. Avoid clichés, slogans, moral commands that begin with Always or Never, references to games or zombies, and attributions to real people. Write in English because the game uses a Latin-only pixel font.
]]

local USER_PROMPT = [[
Write one brand-new, standalone aphorism for the Tree of Wisdom. It must be 45-110 characters, plain ASCII, and sound like a thought the tree arrived at slowly rather than a fortune cookie. Make it specific, humane, unsentimental and memorable. No cliche, no slogan, no command beginning with Always or Never, no game or zombie reference, no attribution, no quotation marks, no numbering. Return only that one line and nothing else.
]]

local function endpoint()
    local aUrl = state.url:gsub('/+$', '')
    if not aUrl:match('/chat/completions$') then
        aUrl = aUrl .. '/chat/completions'
    end
    return aUrl
end

local function build_request_body()
    return '{"model":' .. json_quote(state.model)
        .. ',"messages":[{"role":"system","content":' .. json_quote(SYSTEM_PROMPT)
        .. '},{"role":"user","content":' .. json_quote(USER_PROMPT)
        .. '}],"stream":false,"temperature":0.9}'
end

local function valid_quote(aLine)
    aLine = trim(aLine)
    aLine = aLine:gsub('^%s*%d+[%.%)]%s*', '')
    aLine = aLine:gsub('^%s*[%-%*]%s*', '')
    aLine = trim(aLine)
    if (#aLine >= 2) and ((aLine:sub(1, 1) == '"' and aLine:sub(-1) == '"')
        or (aLine:sub(1, 1) == "'" and aLine:sub(-1) == "'")) then
        aLine = aLine:sub(2, -2)
        aLine = trim(aLine)
    end
    if #aLine < 24 or #aLine > MAX_QUOTE_LENGTH then
        return nil
    end
    if aLine:find('[\128-\255]') then
        return nil
    end
    if aLine:find('^```') or aLine:lower():find('^here') or aLine:find('^%s*%[') then
        return nil
    end
    return aLine
end

local function parse_quote(aContent)
    for aLine in aContent:gmatch('[^\r\n]+') do
        local aClean = valid_quote(aLine)
        if aClean ~= nil then
            return aClean
        end
    end
    return nil
end

local function request_wisdom()
    if state.url == '' or state.model == '' then
        log("Need Base URL + Model")
        return false
    end
    if pvz.http_busy() then
        log("FAIL request: HTTP busy")
        return false
    end
    local aHeaders = { ["Content-Type"] = "application/json" }
    if state.api_key ~= '' then
        aHeaders["Authorization"] = "Bearer " .. state.api_key
    end
    local aOk, anError = pvz.http_start('POST', endpoint(), build_request_body(), aHeaders)
    if not aOk then
        log("FAIL request: %s", short_text(anError, 100))
        return false
    end
    state.pending = true
    state.request_serial = state.request_serial + 1
    log("REQ #%d", state.request_serial)
    return true
end

local function release_wait()
    if state.hold_active then
        pvz.set_tree_wisdom_hold(false)
        state.hold_active = false
    end
    if state.override_active then
        pvz.set_tree_wisdom_text(nil)
        state.override_active = false
    end
    state.awaiting_live = false
end

local function clear_live()
    release_wait()
    state.pending_talk_index = nil
end

local function finish_without_quote()
    release_wait()
    log("RESTORED original text")
    state.pending_talk_index = nil
end

local function handle_http_result(aResult)
    state.pending = false
    local aBoard = pvz.board()
    local aChallenge = aBoard ~= nil and aBoard.challenge or nil
    local aSameSpeech = aChallenge ~= nil and aChallenge.tree_speaking == true
        and aChallenge.tree_talk_index == state.pending_talk_index
    if not state.enabled or not state.awaiting_live or not aSameSpeech then
        if state.hold_active or state.override_active then
            release_wait()
        end
        state.pending_talk_index = nil
        return
    end
    if not aResult.ok then
        log("FAIL HTTP %s: %s", tostring(aResult.status),
            short_text(aResult.error ~= '' and aResult.error or aResult.body, 100))
        finish_without_quote()
        return
    end
    local aContent, aDecodeError = decode_llm_content(aResult.body)
    if aContent == nil then
        log("FAIL response: %s", short_text(aDecodeError, 100))
        finish_without_quote()
        return
    end
    local aQuote = parse_quote(aContent)
    if aQuote == nil then
        log("FAIL response: no usable English line")
        finish_without_quote()
        return
    end
    pvz.set_tree_wisdom_text(aQuote)
    pvz.set_tree_wisdom_hold(false)
    state.hold_active = false
    state.awaiting_live = false
    state.override_active = true
    state.pending_talk_index = nil
    log("SAY %s", aQuote)
end

local function on_tree_wisdom_speech(aEvent)
    if aEvent.c ~= 1 then
        return
    end
    local aTalkIndex = aEvent.a
    local aTreeSize = aEvent.b
    state.tree_mode = true
    state.tree_speaking = true
    state.tree_size = aTreeSize or state.tree_size
    if not state.enabled or state.pending then
        return
    end
    state.pending_talk_index = aTalkIndex
    state.awaiting_live = true
    pvz.set_tree_wisdom_text('...')
    state.override_active = true
    pvz.set_tree_wisdom_hold(true)
    state.hold_active = true
    if not request_wisdom() then
        finish_without_quote()
    end
end

function on_load()
    load_config()
    state.speech_subscription = pvz.on('tree_wisdom_speech', on_tree_wisdom_speech)
    log("loaded")
end

function on_unload()
    if state.speech_subscription ~= nil then
        pvz.off(state.speech_subscription)
        state.speech_subscription = nil
    end
    clear_live()
    if state.pending then
        pvz.http_poll()
        state.pending = false
    end
end

local function log_text(aLines)
    if #aLines == 0 then
        return "(no log yet)"
    end
    local aResult = {}
    for i = #aLines, 1, -1 do
        aResult[#aResult + 1] = tostring(aLines[i])
    end
    return table.concat(aResult, "\n")
end

function on_imgui()
    imgui.TextUnformatted("Tree of Wisdom - LLM oracle")
    if state.tree_mode then
        imgui.TextUnformatted(string.format(
            "Tree size %d   speaking %s   request %s",
            state.tree_size, state.tree_speaking and "yes" or "no",
            state.pending and "pending" or "idle"))
    else
        imgui.TextUnformatted("Enter Tree of Wisdom mode to hear it.")
    end
    imgui.Separator()
    imgui.TextUnformatted("Cloud LLM (OpenAI-compatible)")
    imgui.SetNextItemWidth(-1)
    local aValue, aChanged = imgui.InputText("Base URL##wisdom_llm_url", state.url)
    if aChanged then
        state.url = aValue
        save_config()
    end
    imgui.SetNextItemWidth(-1)
    aValue, aChanged = imgui.InputText("Model##wisdom_llm_model", state.model)
    if aChanged then
        state.model = aValue
        save_config()
    end
    imgui.SetNextItemWidth(-1)
    aValue, aChanged = imgui.InputText("API key##wisdom_llm_api_key", state.api_key, ImGuiInputTextFlags_Password)
    if aChanged then
        state.api_key = aValue
        save_config()
    end
    local aToggled, aEnabled = imgui.Checkbox("Wisdom enabled##wisdom_enabled", state.enabled)
    if aToggled then
        state.enabled = aEnabled == true
        clear_live()
        log("wisdom %s", state.enabled and "enabled" or "disabled")
    end
    imgui.Separator()
    local aWidth, aHeight = imgui.GetContentRegionAvail()
    imgui.InputTextMultiline("##wisdom_log", log_text(state.logs), aWidth,
        math.max(aHeight, 60), ImGuiInputTextFlags_ReadOnly)
end

function on_tick()
    if state.pending then
        local aResult = pvz.http_poll()
        if aResult ~= nil then
            handle_http_result(aResult)
        end
    end

    local aBoard = pvz.board()
    local aChallenge = aBoard ~= nil and aBoard.challenge or nil
    state.tree_mode = aChallenge ~= nil and aChallenge.tree_mode == true
    state.tree_size = state.tree_mode and aChallenge.tree_size or 0
    state.tree_speaking = state.tree_mode and aChallenge.tree_speaking == true

    if not state.enabled or not state.tree_mode then
        if state.awaiting_live or state.override_active or state.hold_active then
            clear_live()
        end
        return
    end

    if not state.tree_speaking and (state.awaiting_live or state.override_active or state.hold_active) then
        clear_live()
    end
end
