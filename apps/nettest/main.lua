-- Net Test
-- Fetches a URL with the http module and shows status, size and the start
-- of the body. Confirm fetches, Left/Right picks a URL, or type a URL over
-- the keyboard and press Enter. Back exits.

local w, h = 480, 800
if smudge and smudge.get_bounds then
    w, h = smudge.get_bounds()
end

local urls = {
    "https://api.github.com/zen",
    "https://example.com/",
    "http://neverssl.com/",
}
local url_index = 1
local typed_url = nil      -- set while typing a custom URL
local state = "idle"       -- idle | wifi | loading | done
local result = nil
local started_ms = 0
local elapsed_ms = 0

local function current_url()
    return typed_url or urls[url_index]
end

local function fetch()
    if http.busy() then return end
    if not wifi.is_connected() then
        state = "wifi"
        wifi.connect()
        return
    end
    state = "loading"
    result = nil
    started_ms = smudge.millis()
    local ok, why = http.get(current_url(), { max_size = 4096 }, function(resp)
        elapsed_ms = smudge.millis() - started_ms
        result = resp
        state = "done"
        smudge.request_update()
    end)
    if not ok then
        state = "done"
        result = { ok = false, error = why }
    end
    smudge.request_update()
end

function on_wifi(connected)
    if connected then
        fetch()
    else
        state = "done"
        result = { ok = false, error = "wifi not connected" }
    end
end

function on_init()
    if wifi.is_connected() then fetch() end
    if keyboard then
        keyboard.on_key(function(ev)
            if ev.key == "enter" then
                if typed_url and #typed_url > 0 then fetch() end
            elseif ev.key == "backspace" then
                if typed_url then typed_url = typed_url:sub(1, -2) end
            elseif ev.key == "escape" then
                typed_url = nil
            elseif ev.key == "char" and not ev.ctrl then
                typed_url = (typed_url or "") .. ev.char
            end
            smudge.request_update()
        end)
    end
end

local function wrap_lines(text, max_lines)
    local out = {}
    for line in (text .. "\n"):gmatch("([^\n]*)\n") do
        line = line:gsub("\r", "")
        while #line > 44 and #out < max_lines do
            out[#out + 1] = line:sub(1, 44)
            line = line:sub(45)
        end
        if #out >= max_lines then break end
        out[#out + 1] = line
    end
    return out
end

function on_draw()
    smudge.clear()
    smudge.header("Net Test", wifi.is_connected() and "Wi-Fi on" or "Wi-Fi off")
    local lh = smudge.line_height() + 4
    local y = 104

    smudge.text(20, y, "URL:")
    y = y + lh
    for _, line in ipairs(wrap_lines(current_url() .. (typed_url and "_" or ""), 2)) do
        smudge.text(24, y, line)
        y = y + lh
    end
    y = y + 10

    if state == "loading" then
        smudge.text(20, y, "Loading...")
    elseif state == "wifi" then
        smudge.text(20, y, "Connecting to Wi-Fi...")
    elseif state == "done" and result then
        if result.ok then
            smudge.text(20, y, string.format("HTTP %d, %d bytes%s, %d ms", result.status, #result.body,
                result.truncated and " (cut)" or "", elapsed_ms))
            y = y + lh + 6
            smudge.rect(16, y - 4, w - 32, 12 * lh + 8)
            for i, line in ipairs(wrap_lines(result.body, 12)) do
                smudge.text(24, y + (i - 1) * lh, line)
            end
        else
            smudge.text(20, y, "Error: " .. tostring(result.error))
        end
    else
        smudge.text(20, y, "Press Confirm to fetch")
    end

    smudge.button_hints("Exit", "Fetch", "Prev", "Next")
end

function on_button(btn, pressed)
    if not pressed then return end
    if btn == "back" then
        smudge.exit()
    elseif btn == "confirm" then
        fetch()
    elseif btn == "left" or btn == "page_back" then
        typed_url = nil
        url_index = (url_index - 2) % #urls + 1
    elseif btn == "right" or btn == "page_forward" then
        typed_url = nil
        url_index = url_index % #urls + 1
    end
end
