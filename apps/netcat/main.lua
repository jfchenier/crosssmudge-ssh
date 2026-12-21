-- Netcat
-- Opens a plain TCP connection with the net module. Type host:port and press
-- Enter to connect, then type lines to send (Enter sends with CRLF). What the
-- server sends is shown below. Confirm connects to the selected target,
-- Left/Right picks one, Back closes the connection or exits.

local targets = {
    "tcpbin.com:4242",   -- public echo server
    "towel.blinkenlights.nl:23",
}
local target_index = 1
local typed = ""           -- host:port while disconnected, the line to send while connected
local sock = nil
local sock_target = ""
local status = "Press Confirm or type host:port"
local lines = { "" }
local MAX_LINES = 200
local COLS = 44

local function add_text(text)
    for i = 1, #text do
        local c = text:sub(i, i)
        if c == "\n" then
            lines[#lines + 1] = ""
        elseif c ~= "\r" then
            if #lines[#lines] >= COLS then lines[#lines + 1] = "" end
            lines[#lines] = lines[#lines] .. c
        end
    end
    while #lines > MAX_LINES do table.remove(lines, 1) end
end

local function close()
    if sock then sock:close() end
    sock = nil
end

local function connect(spec)
    local host, port = spec:match("^([^:]+):(%d+)$")
    if not host then
        status = "Use host:port"
        return
    end
    if not wifi.is_connected() then
        status = "Connecting to Wi-Fi..."
        wifi.connect()
        return
    end
    close()
    local why
    sock, why = net.connect(host, tonumber(port), { timeout_ms = 10000 })
    sock_target = spec
    status = sock and ("Connecting to " .. spec .. "...") or ("Error: " .. tostring(why))
    typed = ""
end

local function current_target()
    if not sock and #typed > 0 then return typed end
    return targets[target_index]
end

function on_net(s, event, info)
    if s ~= sock then return end
    if event == "open" then
        status = "Connected to " .. sock_target
    elseif event == "data" then
        local data = s:receive()
        if data then add_text(data) end
    else
        status = (event == "error" and "Error: " or "Closed: ") .. tostring(info)
        close()
    end
    smudge.request_update()
end

function on_wifi(connected)
    if connected then connect(current_target()) else status = "Wi-Fi not connected" end
    smudge.request_update()
end

function on_init()
    keyboard.on_key(function(ev)
        if ev.key == "enter" then
            if sock then
                local ok, why = sock:send(typed .. "\r\n")
                if not ok then status = "Send failed: " .. tostring(why) end
                typed = ""
            elseif #typed > 0 then
                connect(typed)
            end
        elseif ev.key == "backspace" then
            typed = typed:sub(1, -2)
        elseif ev.key == "escape" then
            typed = ""
        elseif ev.key == "char" and not ev.ctrl then
            typed = typed .. ev.char
        end
        smudge.request_update()
    end)
end

function on_draw()
    smudge.clear()
    smudge.header("Netcat", wifi.is_connected() and "Wi-Fi on" or "Wi-Fi off")
    local lh = smudge.line_height() + 4
    local y = 104
    smudge.text(20, y, status)
    y = y + lh
    local prompt = sock and "> " or "Target: "
    local shown = (sock or #typed > 0) and typed or current_target()
    smudge.text(20, y, prompt .. shown .. "_")
    y = y + lh + 6
    local rows = 20
    local first = math.max(1, #lines - rows + 1)
    for i = first, #lines do
        smudge.text(24, y, lines[i])
        y = y + lh
    end
    smudge.button_hints(sock and "Close" or "Exit", "Connect", "Prev", "Next")
end

function on_button(btn, pressed)
    if not pressed then return end
    if btn == "back" then
        if sock then
            close()
            status = "Closed"
        else
            smudge.exit()
        end
    elseif btn == "confirm" then
        connect(current_target())
    elseif btn == "left" then
        typed = ""
        target_index = (target_index - 2) % #targets + 1
    elseif btn == "right" then
        typed = ""
        target_index = target_index % #targets + 1
    end
    smudge.request_update()
end

function on_exit()
    close()
end
