-- LLM-generated wisdom for the Tree of Wisdom.
-- The script pre-generates short aphorisms through an OpenAI-compatible API
-- and swaps the speech-bubble text only while the tree is talking.

local state = {
    enabled = true,
    logs = {},
    warned = {},
    url = "https://api.openai.com/v1",
    model = "",
    api_key = "",
    quotes = {},
    pending = false,
    request_serial = 0,
    next_request_at = 0,
    force_request = false,
    was_speaking = false,
    last_talk_index = nil,
    awaiting_live = false,
    override_active = false,
    tree_mode = false,
    tree_size = 0,
    tree_speaking = false,
}

local BATCH_LINES = 8
local POOL_LOW = 3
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

local function quote_known(aQuote)
    for _, aKnown in ipairs(state.quotes) do
        if aKnown == aQuote then
            return true
        end
    end
    return false
end

local function load_quotes()
    local aFile = io.open(pvz.script_dir .. '/wisdom_quotes.txt', 'r')
    if aFile == nil then
        return
    end
    for aLine in aFile:lines() do
        local aQuote = valid_quote(aLine:gsub('\r$', ''))
        if aQuote ~= nil and not quote_known(aQuote) then
            state.quotes[#state.quotes + 1] = aQuote
        end
    end
    aFile:close()
end

local function save_quotes()
    local aFile = io.open(pvz.script_dir .. '/wisdom_quotes.txt', 'w')
    if aFile == nil then
        return
    end
    for _, aQuote in ipairs(state.quotes) do
        aFile:write(aQuote .. '\n')
    end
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
Write 8 brand-new, standalone aphorisms for the Tree of Wisdom. Each must be 45-110 characters, plain ASCII, and sound like a thought the tree arrived at slowly rather than a fortune cookie. Vary the themes within the batch and make each one specific and memorable. Return only the eight lines, one per line, with no numbering, no bullet points, no quotation marks, and no extra commentary.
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
        .. '}],"stream":false,"temperature":0.9,"max_tokens":500}'
end

local function take_quote()
    if #state.quotes == 0 then
        return nil
    end
    local aQuote = table.remove(state.quotes, 1)
    save_quotes()
    return aQuote
end

local function use_quote_now(aQuote)
    pvz.set_tree_wisdom_text(aQuote)
    state.override_active = true
    state.awaiting_live = false
    log("SAY %s", aQuote)
end

local function parse_quotes(aContent)
    local aQuotes = {}
    for aLine in aContent:gmatch('[^\r\n]+') do
        local aClean = valid_quote(aLine)
        if aClean ~= nil and not quote_known(aClean) then
            local aDuplicate = false
            for _, aExisting in ipairs(aQuotes) do
                if aExisting == aClean then
                    aDuplicate = true
                    break
                end
            end
            if not aDuplicate then
                aQuotes[#aQuotes + 1] = aClean
            end
        end
    end
    return aQuotes
end

local function request_wisdom(aNow)
    if state.url == '' or state.model == '' then
        state.next_request_at = aNow + 150
        if not state.warned.config then
            state.warned.config = true
            log("Need Base URL + Model")
        end
        return
    end
    if pvz.http_busy() then
        return
    end
    local aHeaders = { ["Content-Type"] = "application/json" }
    if state.api_key ~= '' then
        aHeaders["Authorization"] = "Bearer " .. state.api_key
    end
    local aOk, anError = pvz.http_start('POST', endpoint(), build_request_body(), aHeaders)
    if not aOk then
        state.next_request_at = aNow + 150
        log("FAIL request: %s", short_text(anError, 100))
        return
    end
    state.pending = true
    state.force_request = false
    state.request_serial = state.request_serial + 1
    log("REQ #%d", state.request_serial)
end

local function handle_http_result(aResult, aNow)
    state.pending = false
    if not aResult.ok then
        local aDetail = short_text(aResult.error ~= '' and aResult.error or aResult.body, 100)
        if aDetail ~= '' then
            log("FAIL HTTP %s: %s", tostring(aResult.status), aDetail)
        else
            log("FAIL HTTP %s", tostring(aResult.status))
        end
        state.next_request_at = aNow + 150
        return
    end
    local aContent, aDecodeError = decode_llm_content(aResult.body)
    if aContent == nil then
        log("FAIL response: %s", short_text(aDecodeError, 100))
        state.next_request_at = aNow + 150
        return
    end
    local aQuotes = parse_quotes(aContent)
    if #aQuotes == 0 then
        log("FAIL quotes: none usable")
        state.next_request_at = aNow + 150
        return
    end
    for _, aQuote in ipairs(aQuotes) do
        if not quote_known(aQuote) then
            state.quotes[#state.quotes + 1] = aQuote
        end
    end
    save_quotes()
    log("GOT %d quotes (pool %d)", #aQuotes, #state.quotes)
    if state.enabled and state.awaiting_live then
        local aChallenge = pvz.board() and pvz.board().challenge
        if aChallenge ~= nil and aChallenge.tree_speaking then
            local aQuote = take_quote()
            if aQuote ~= nil then
                use_quote_now(aQuote)
            end
        end
    end
end

local function clear_override()
    if state.override_active or state.was_speaking then
        pvz.set_tree_wisdom_text(nil)
    end
    state.override_active = false
    state.was_speaking = false
    state.last_talk_index = nil
    state.awaiting_live = false
end

function on_load()
    load_config()
    load_quotes()
    log("loaded (%d cached)", #state.quotes)
end

function on_unload()
    pvz.set_tree_wisdom_text(nil)
end

function ui_layout()
    local items = {}
    items[#items + 1] = { type = "text", text = "Tree of Wisdom - LLM oracle" }
    if state.tree_mode then
        items[#items + 1] = { type = "text", text = string.format(
            "Tree size %d   speaking %s   pool %d   request %s",
            state.tree_size, state.tree_speaking and "yes" or "no", #state.quotes,
            state.pending and "pending" or "idle") }
    else
        items[#items + 1] = { type = "text", text = "Enter Tree of Wisdom mode to hear it." }
    end
    items[#items + 1] = { type = "separator" }
    items[#items + 1] = { type = "text", text = "Cloud LLM (OpenAI-compatible)" }
    items[#items + 1] = { type = "input", id = "llm_url", label = "Base URL", value = state.url }
    items[#items + 1] = { type = "input", id = "llm_model", label = "Model", value = state.model }
    items[#items + 1] = { type = "input", id = "llm_api_key", label = "API key", value = state.api_key, password = true }
    items[#items + 1] = { type = "checkbox", id = "enabled", label = "Wisdom enabled", value = state.enabled }
    items[#items + 1] = { type = "button", id = "generate_now", label = "Generate now" }
    items[#items + 1] = { type = "button", id = "clear_quotes", label = "Clear quotes" }
    items[#items + 1] = { type = "separator" }
    items[#items + 1] = { type = "log", id = "wisdom_log", lines = state.logs }
    return items
end

function on_ui_event(id, value)
    if id == "enabled" then
        state.enabled = value == true
        state.next_request_at = 0
        state.warned.config = nil
        if not state.enabled then
            clear_override()
        end
        log("wisdom %s", state.enabled and "enabled" or "disabled")
    elseif id == "llm_url" then
        state.url = value
        state.warned.config = nil
        save_config()
    elseif id == "llm_model" then
        state.model = value
        state.warned.config = nil
        save_config()
    elseif id == "llm_api_key" then
        state.api_key = value
        state.warned.config = nil
        save_config()
    elseif id == "generate_now" then
        state.force_request = true
        state.next_request_at = 0
        log("generate requested")
    elseif id == "clear_quotes" then
        state.quotes = {}
        save_quotes()
        log("quotes cleared")
    end
end

function on_tick()
    local aNow = (pvz.app() or {}).app_counter or 0
    if state.pending then
        local aResult = pvz.http_poll()
        if aResult ~= nil then
            if state.enabled then
                handle_http_result(aResult, aNow)
            else
                state.pending = false
            end
        end
    end

    local aBoard = pvz.board()
    local aChallenge = aBoard ~= nil and aBoard.challenge or nil
    state.tree_mode = aChallenge ~= nil and aChallenge.tree_mode == true
    state.tree_size = state.tree_mode and aChallenge.tree_size or 0
    state.tree_speaking = state.tree_mode and aChallenge.tree_speaking == true

    if not state.enabled or not state.tree_mode then
        clear_override()
        return
    end

    if state.tree_speaking then
        local aNewSpeech = not state.was_speaking
            or state.last_talk_index ~= aChallenge.tree_talk_index
        if aNewSpeech then
            state.was_speaking = true
            state.last_talk_index = aChallenge.tree_talk_index
            local aQuote = take_quote()
            if aQuote ~= nil then
                use_quote_now(aQuote)
            else
                pvz.set_tree_wisdom_text('...')
                state.override_active = true
                state.awaiting_live = true
            end
        end
    else
        if state.was_speaking or state.override_active then
            clear_override()
        end
    end

    if not state.pending and not pvz.http_busy()
        and (state.force_request or #state.quotes < POOL_LOW)
        and aNow >= (state.next_request_at or 0) then
        request_wisdom(aNow)
    end
end
