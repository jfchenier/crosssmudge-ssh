-- Key Test
-- Shows every key event the keyboard module delivers, and a small line
-- editor, so typing over USB serial (or later a BLE keyboard) can be checked
-- on the device. Back exits.

local w, h = 480, 800
if smudge and smudge.get_bounds then
    w, h = smudge.get_bounds()
end

local MAX_LINES = 10
local MAX_LOG = 6

local lines = { "" }   -- typed text, last entry is the line being edited
local log = {}         -- most recent key events, newest first
local key_count = 0

local function push_log(entry)
    table.insert(log, 1, entry)
    if #log > MAX_LOG then table.remove(log) end
end

-- Drop the last UTF-8 character of s.
local function drop_last_char(s)
    local cut = #s
    while cut > 0 do
        local b = s:byte(cut)
        cut = cut - 1
        if b < 0x80 or b >= 0xC0 then break end
    end
    return s:sub(1, cut)
end

local function describe(ev)
    local mods = {}
    if ev.ctrl then mods[#mods + 1] = "Ctrl" end
    if ev.alt then mods[#mods + 1] = "Alt" end
    if ev.shift then mods[#mods + 1] = "Shift" end
    local name = ev.key
    if ev.key == "char" then
        name = "'" .. ev.char .. "'"
    end
    if #mods > 0 then
        return table.concat(mods, "+") .. "+" .. name
    end
    return name
end

local function handle_key(ev)
    key_count = key_count + 1
    push_log(describe(ev))

    local cur = lines[#lines]
    if ev.key == "char" and not ev.ctrl and not ev.alt then
        lines[#lines] = cur .. ev.char
    elseif ev.key == "backspace" then
        lines[#lines] = drop_last_char(cur)
    elseif ev.key == "enter" then
        lines[#lines + 1] = ""
        if #lines > MAX_LINES then table.remove(lines, 1) end
    elseif ev.key == "char" and ev.ctrl and ev.char == "l" then
        lines = { "" }
    end
    smudge.request_update()
end

function on_init()
    if keyboard then
        keyboard.on_key(handle_key)
    end
end

local function status_text()
    if not keyboard then
        return "No keyboard permission"
    end
    local src = keyboard.sources()
    local parts = {}
    if src.serial then parts[#parts + 1] = "USB serial" end
    if src.ble then parts[#parts + 1] = "Bluetooth" end
    if #parts == 0 then return "No keyboard connected" end
    return "Input: " .. table.concat(parts, ", ")
end

function on_draw()
    smudge.clear()
    smudge.header("Key Test", status_text())

    local lh = smudge.line_height() + 4
    local y = 104

    smudge.text(20, y, "Typed text (Ctrl+L clears):")
    y = y + lh
    smudge.rect(16, y - 4, w - 32, MAX_LINES * lh + 8)
    for i, line in ipairs(lines) do
        local shown = line
        if i == #lines then shown = shown .. "_" end
        smudge.text(24, y + (i - 1) * lh, shown)
    end
    y = y + MAX_LINES * lh + 20

    smudge.text(20, y, string.format("Last keys (%d total):", key_count))
    y = y + lh
    for i, entry in ipairs(log) do
        smudge.text(24, y + (i - 1) * lh, entry)
    end

    smudge.button_hints("Exit", "", "", "")
end

function on_button(btn, pressed)
    if not pressed then return end
    if btn == "btn1" or btn == "back" then
        smudge.exit()
    end
end
