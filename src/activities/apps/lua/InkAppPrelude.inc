R"INKAPP(
-- Licorice (InkApp) API on top of smudge.*, http and wifi. See InkApp.h.
local N, smudge, http, wifi = __ink, smudge, http, wifi
__ink = nil

local app = {}          -- the app's globals
local ctx, g = {}, {}
local now = smudge.millis

local function int(v, default)
  v = tonumber(v)
  return v and math.floor(v + 0.5) or default
end

-- manifest ---------------------------------------------------------------------

local manifest = N.json_decode(N.read(N.app_dir .. "/manifest.json") or "")
if type(manifest) ~= "table" then error("manifest.json is not valid", 0) end
if not tostring(manifest.api):match("^2%.") then
  error("This app uses Licorice API " .. tostring(manifest.api) .. ". Only API 2.x apps can run here.", 0)
end
for _, need in ipairs(type(manifest.requires) == "table" and manifest.requires or {}) do
  error("This app needs '" .. tostring(need) .. "', which this firmware doesn't have.", 0)
end

-- frames -----------------------------------------------------------------------

local MAX_PARTIAL = 29  -- then one full refresh clears the ghosting, as on Licorice
local partials, own_full = 0, false

function ctx:invalidate(mode)
  if mode == "full" or partials >= MAX_PARTIAL then
    own_full = true
    smudge.full_refresh()
  else
    smudge.request_update()
  end
  return true
end

-- timers -----------------------------------------------------------------------

local timers = {}

function ctx:after(ms, fn)
  local t = { at = now() + int(ms, 0), fn = fn }
  function t:cancel() self.fn = nil return true end
  timers[#timers + 1] = t
  return t
end

local tick_ms, tick_at
function ctx:set_tick(ms)
  tick_ms = int(ms, 0)
  if tick_ms <= 0 then tick_ms = nil else tick_at = now() + tick_ms end
end

local function run_timers()
  local t, due = now(), nil
  for i = #timers, 1, -1 do
    -- the difference stays right when the 32-bit clock wraps
    if t - timers[i].at >= 0 then
      due = due or {}
      table.insert(due, 1, table.remove(timers, i))
    end
  end
  for _, e in ipairs(due or {}) do
    if e.fn then e.fn(ctx) end
  end
  if tick_ms and t - tick_at >= 0 then
    tick_at = t + tick_ms
    if app.on_tick then app.on_tick(ctx) end
  end
end

-- files ------------------------------------------------------------------------

local MAX_WRITE = 262144

local function store(dir, valid)
  local s = {}
  local function path(name)
    if type(name) == "string" and #name > 0 and valid(name) then return dir .. "/" .. name end
  end
  function s:read(name, offset, len)
    local p = path(name)
    if not p then return nil, "invalid_argument" end
    local data = N.read(p, int(offset, 0), int(len, -1))
    if not data then return nil, "not_found" end
    return data
  end
  function s:size(name)
    local p = path(name)
    if not p then return nil, "invalid_argument" end
    local size = N.size(p)
    if not size then return nil, "not_found" end
    return size
  end
  function s:append(name, data)
    local p = path(name)
    if not p or type(data) ~= "string" then return nil, "invalid_argument" end
    if #data > MAX_WRITE then return nil, "limit_exceeded" end
    if not N.append(p, data) then return nil, "io_error" end
    return true
  end
  function s:list() return N.list(dir) end
  function s:write(name, data)
    local p = path(name)
    if not p or type(data) ~= "string" then return nil, "invalid_argument" end
    if #data > MAX_WRITE then return nil, "limit_exceeded" end
    if not N.write(p, data) then return nil, "io_error" end
    return true
  end
  function s:exists(name)
    local p = path(name)
    return p ~= nil and N.exists(p)
  end
  function s:remove(name)
    local p = path(name)
    if not p then return nil, "invalid_argument" end
    return N.remove(p)
  end
  return s
end

ctx.storage = store(N.storage_dir, function(n)
  return #n <= 64 and n:match("^[a-z0-9_-][a-z0-9._-]*$") ~= nil
end)
ctx.storage.append = nil
ctx.files = store(N.files_dir, function(n)
  return #n <= 128 and not n:find('[/\\:*?"<>|~%c]') and n:sub(1, 1) ~= "."
end)
ctx.files.path = N.files_dir
function ctx.files:folder() return nil, "not_supported" end

local function package_path(name)
  if type(name) ~= "string" or name == "" or name:find("..", 1, true) or name:find("[\\%c]") then return nil end
  return N.app_dir .. "/" .. name
end
-- An app's data files are in its data folder.
local function package_file(name)
  local p = package_path(name)
  if not p then return nil, "invalid_argument" end
  local in_data = package_path("data/" .. name)
  if N.size(in_data) then return in_data end
  if N.size(p) then return p end
  return nil, "not_found"
end
ctx.package = {
  read = function(_, name)
    local p, err = package_file(name)
    if not p then return nil, err end
    local data = N.read(p)
    if not data then return nil, "limit_exceeded" end
    return data
  end,
  exists = function(_, name) return package_file(name) ~= nil end,
  size = function(_, name)
    local p, err = package_file(name)
    if not p then return nil, err end
    return N.size(p)
  end,
  cache_stats = function() return {} end,
}

-- Reads a text file line by line without holding all of it.
function ctx.package:open_text(name)
  local p, err = package_file(name)
  if not p then return nil, err end
  local size = N.size(p)
  local CHUNK = 4096
  local f, pos, buf, buf_at = {}, 0, "", 0  -- buf holds the file from buf_at on
  function f:read_line()
    if pos >= size then return nil end
    local parts = {}
    while pos < size do
      if pos < buf_at or pos >= buf_at + #buf then
        buf, buf_at = N.read(p, pos, CHUNK) or "", pos
        if buf == "" then break end
      end
      local from = pos - buf_at + 1
      local nl = buf:find("\n", from, true)
      parts[#parts + 1] = buf:sub(from, nl and nl - 1 or -1)
      pos = nl and buf_at + nl or buf_at + #buf
      if nl then break end
    end
    return (table.concat(parts):gsub("\r$", ""))
  end
  function f:seek(to)
    pos = math.max(0, int(to, 0))
    return true
  end
  function f:tell() return pos end
  function f:close()
    pos, buf = size, ""
    return true
  end
  return f
end

ctx.json = {
  encode = function(_, v) return N.json_encode(v) end,
  decode = function(_, s) return N.json_decode(s) end,
}

local STATE = "_state.json"
do
  local s = ctx.storage:read(STATE)
  local v = s and N.json_decode(s)
  ctx.state = type(v) == "table" and v or {}
end
function ctx:save_state()
  local s = type(ctx.state) == "table" and N.json_encode(ctx.state)
  return s and ctx.storage:write(STATE, s)
end

-- bytes ------------------------------------------------------------------------

local function check_string(s)
  if type(s) ~= "string" then error("bad argument (string expected, got " .. type(s) .. ")", 3) end
  return s
end

ctx.random = {
  bytes = function(_, n)
    n = int(n)
    if not n or n < 1 or n > 1024 then return nil, "invalid_argument" end
    return N.random(n)
  end,
  uuid = function()
    local b = { N.random(16):byte(1, 16) }
    b[7], b[9] = b[7] & 0x0F | 0x40, b[9] & 0x3F | 0x80
    return ("%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x"):format(table.unpack(b))
  end,
}
ctx.hash = {
  sha256 = function(_, s) return N.sha256(check_string(s)) end,
  crc32 = function(_, s) return N.crc32(check_string(s)) end,
  hmac_sha256 = function(_, key, s)
    if #check_string(key) > 64 then key = N.sha256(key) end
    key = key .. ("\0"):rep(64 - #key)
    local function pad(x) return (key:gsub(".", function(c) return string.char(c:byte() ~ x) end)) end
    return N.sha256(pad(0x5C) .. N.sha256(pad(0x36) .. check_string(s)))
  end,
}
ctx.hex = {
  encode = function(_, s)
    return (check_string(s):gsub(".", function(c) return ("%02x"):format(c:byte()) end))
  end,
  decode = function(_, s)
    if #check_string(s) % 2 == 1 or s:find("%X") then return nil, "invalid_argument" end
    return (s:gsub("..", function(h) return string.char(tonumber(h, 16)) end))
  end,
}
ctx.base64 = {
  encode = function(_, s, o) return N.base64_encode(check_string(s), o and o.url and true or false) end,
  decode = function(_, s)
    local v = N.base64_decode(check_string(s))
    if not v then return nil, "invalid_argument" end
    return v
  end,
}
local function url_encode(s)
  return (tostring(s):gsub("[^%w._~-]", function(c) return ("%%%02X"):format(c:byte()) end))
end
ctx.url = {
  encode = function(_, s) return url_encode(s) end,
  decode = function(_, s)
    return (check_string(s):gsub("%%(%x%x)", function(h) return string.char(tonumber(h, 16)) end))
  end,
  query = function(_, t)
    local items = {}
    for k, v in pairs(t) do items[#items + 1] = url_encode(k) .. "=" .. url_encode(v) end
    table.sort(items)
    return table.concat(items, "&")
  end,
}

-- device -----------------------------------------------------------------------

ctx.api = "2.33"
ctx.capabilities = { image_decode = true, image_transform = true }
ctx.device = {
  name = "book",
  model = smudge.get_device():lower():gsub("^xteink ", ""):gsub(" ", "_"),
  firmware = "CrossSmudge " .. smudge.version(),
  battery = function() return { percent = smudge.get_battery(), charging = N.charging() } end,
  display = function() return { dark = false } end,
}
local awake  -- when the app stops holding the reader awake
function ctx.device:keep_awake(ms)
  ms = int(ms, 0)
  awake = ms > 0 and now() + math.min(ms, 600000) or nil
  smudge.prevent_sleep(awake ~= nil)
  return true
end
local function log(_, ...)
  local p = table.pack(...)
  for i = 1, p.n do p[i] = tostring(p[i]) end
  smudge.log(table.concat(p, " "))
end
ctx.log = { info = log, warn = log, error = log }
ctx.gc = {
  collect = function() collectgarbage() return true end,
  count = function() return math.floor(collectgarbage("count") * 1024) end,
}
-- Licorice stops an app that computes for too long. We don't, so there is
-- nothing to extend.
ctx.budget = { extend = function() return true end }
function ctx:quit() smudge.exit() end

local function days_since_1970(y, m, d)
  if m <= 2 then y, m = y - 1, m + 12 end
  return 365 * y + y // 4 - y // 100 + y // 400 + (153 * (m - 3) + 2) // 5 + d - 719469
end

-- The reader's clock counts minutes. Seconds come from the uptime, kept within
-- the minute the clock shows.
local anchor, anchor_ms
local function local_seconds(d)
  local minute = (days_since_1970(d.year, d.month, d.day) * 1440 + d.hour * 60 + d.min) * 60
  local t = anchor and anchor + (now() - anchor_ms) // 1000
  if not t or t < minute or t > minute + 59 then
    t = t and t > minute and t < minute + 120 and minute + 59 or minute + d.sec
    anchor, anchor_ms = t, now()
  end
  return t
end

ctx.clock = {
  now = function()
    local d = smudge.get_date()
    local t = local_seconds(d)
    return { valid = d.valid, year = d.year, month = d.month, day = d.day, hour = d.hour, minute = d.min,
      second = t % 60, weekday = d.wday - 1, offset_minutes = d.offset_minutes, local_sec = t,
      epoch_sec = t - d.offset_minutes * 60, hour12 = false, date_order = "ymd", date_sep = "-" }
  end,
  millis = function() return now() end,
}

do
  local w, h = smudge.get_bounds()
  ctx.screen = { width = w, height = h, orientation = "portrait", gray_levels = 2 }
  local top, right, bottom, left = N.insets()
  ctx.screen.occlusion = { top = top, right = right, bottom = bottom, left = left }
end

-- translations: lang/<locale>.tsv, one "key<TAB>text" per line -------------------

local words
local function load_words(locale)
  local text = N.read(N.app_dir .. "/lang/" .. locale .. ".tsv")
  if not text then return nil end
  local t = {}
  for line in text:gmatch("[^\r\n]+") do
    local key, value = line:match("^([^\t]+)\t(.*)$")
    if key then t[key] = value end
  end
  return t
end
ctx.i18n = { locale = N.locale:lower():gsub("_.*", "") }
function ctx.i18n:t(key, params)
  words = words or load_words(self.locale) or load_words("en") or {}
  local s = words[key] or tostring(key)
  if type(params) ~= "table" then return s end
  return (s:gsub("{([%w_]+)}", function(name)
    local v = params[name]
    if v == nil then v = params[tonumber(name)] end
    return v ~= nil and tostring(v) or nil
  end))
end

-- fonts ------------------------------------------------------------------------

local fonts = {}

local function lay(f, s, w, h, o, want_lines)
  o = o or {}
  return N.layout(tostring(s), f.draw_px, f.line_height, w, h, int(o.line_gap, 0), o.wrap, o.overflow,
    o.bold and true or false, want_lines)
end

-- sample: text the font has to show. As on Licorice, px is set only when it can.
local function font(px, name, sample)
  px = math.max(8, math.min(96, int(px, 24)))
  local covered = type(sample) ~= "string" or N.covers(sample, px)
  local id = (name or px) .. (covered and "" or "?")
  local f = fonts[id]
  if not f then
    f = { name = name or tostring(px), px = covered and px or nil, draw_px = px, line_height = (px * 6 + 2) // 5 }
    f.ascent = N.ascent(px, f.line_height)
    function f:measure(s, o) return N.measure(tostring(s), px, o and o.bold and true or false) end
    function f:layout(s, w, h, o)
      local count, height, consumed = lay(self, s, w, h, o)
      return count, height, consumed
    end
    fonts[id] = f
  end
  return f
end
-- Line heights of 20, 24 and 30, which apps lay their boxes out for.
ctx.fonts = {
  small = font(17, "small"), medium = font(20, "medium"), large = font(25, "large"),
  size = function(_, px, sample) return font(px, nil, sample) end,
}

-- drawing ----------------------------------------------------------------------

local NONE = {}
local function ink(o) return (o.color or 15) >= 8 end

function g:size() return ctx.screen.width, ctx.screen.height end

function g:clear(color)
  smudge.clear()
  if color and color ~= 0 then smudge.rect(0, 0, ctx.screen.width, ctx.screen.height, true, true) end
  return true
end

function g:rect(x, y, w, h, o)
  o = o or NONE
  if w <= 0 or h <= 0 then return true end
  local r = int(o.radius, 0)
  if o.fill then
    if r > 0 then smudge.rounded_rect(x, y, w, h, r, true, ink(o)) else smudge.rect(x, y, w, h, true, ink(o)) end
  else
    local lw = int(o.line_width, 1)
    if r > 0 then smudge.rounded_rect(x, y, w, h, r, false, lw, ink(o))
    else smudge.rect(x, y, w, h, false, lw, ink(o)) end
  end
  return true
end

-- From start clockwise to stop, in degrees; 0 is 3 o'clock.
function g:arc(x, y, r, start, stop, o)
  o = o or NONE
  local span = (stop - start) % 360
  if r <= 0 or span == 0 then return true end
  local lw = int(o.line_width, 1)
  local mid = r - lw / 2  -- the stroke lies inside the radius
  local steps = math.max(2, math.ceil(span / 360 * math.max(12, r)))
  local px, py
  for i = 0, steps do
    local a = math.rad(start + span * i / steps)
    local qx, qy = x + mid * math.cos(a), y + mid * math.sin(a)
    if px then N.line(px, py, qx, qy, lw, ink(o)) end
    px, py = qx, qy
  end
  return true
end

function g:circle(x, y, r, o)
  o = o or NONE
  if r <= 0 then return true end
  if o.fill then smudge.circle(x, y, r, true, ink(o))
  else smudge.circle(x, y, r, false, int(o.line_width, 1), ink(o)) end
  return true
end

function g:line(x1, y1, x2, y2, o)
  o = o or NONE
  N.line(x1, y1, x2, y2, int(o.line_width, 1), ink(o))
  return true
end

function g:polyline(p, o)
  o = o or NONE
  if #p < 4 or #p % 2 == 1 then return nil, "invalid_argument" end
  local lw, c = int(o.line_width, 1), ink(o)
  for i = 1, #p - 3, 2 do N.line(p[i], p[i + 1], p[i + 2], p[i + 3], lw, c) end
  return true
end

function g:polygon(p, o)
  o = o or NONE
  if #p < 6 or #p % 2 == 1 then return nil, "invalid_argument" end
  if #p > 256 then return nil, "limit_exceeded" end
  if o.fill then
    N.polygon(p, ink(o))
  else
    self:polyline(p, o)
    self:line(p[#p - 1], p[#p], p[1], p[2], o)
  end
  return true
end

-- One line, with its top left corner at x, y.
local function draw_line(f, x, y, s, o)
  local c = ink(o)
  N.text(x, y, s, f.draw_px, f.line_height, o.bold and true or false, c)
  if not (o.underline or o.strike) then return end
  local w, thick = f:measure(s, o), math.max(1, (f.line_height + 12) // 24)
  if w <= 0 then return end
  if o.underline then smudge.rect(x, y + math.min(f.ascent + 1, f.line_height - thick), w, thick, true, c) end
  if o.strike then smudge.rect(x, y + f.line_height // 2 - thick // 2, w, thick, true, c) end
end

function g:text(x, y, s, o)
  o = o or NONE
  local f = o.font or ctx.fonts.medium
  s = tostring(s)
  if o.align == "center" then x = x - f:measure(s, o) // 2
  elseif o.align == "right" then x = x - f:measure(s, o) end
  if o.valign == "middle" then y = y - f.line_height // 2
  elseif o.valign == "bottom" then y = y - f.line_height
  elseif o.valign == "baseline" then y = y - f.ascent end
  draw_line(f, x, y, s, o)
  return true
end

function g:text_box(x, y, w, h, s, o)
  o = o or NONE
  local f = o.font or ctx.fonts.medium
  local _, height, _, lines = lay(f, s, w, h, o, true)
  if o.valign == "middle" then y = y + h // 2 - height // 2
  elseif o.valign == "bottom" then y = y + h - height end
  for _, line in ipairs(lines) do
    local at = x
    if o.align == "center" then at = x + w // 2 - f:measure(line, o) // 2
    elseif o.align == "right" then at = x + w - f:measure(line, o) end
    if line ~= "" then draw_line(f, at, y, line, o) end
    y = y + f.line_height + int(o.line_gap, 0)
  end
  return true
end

function g:image(img, x, y, o)
  o = o or NONE
  if type(img) ~= "table" or type(img.bits) ~= "string" then return nil, "invalid_argument" end
  local sx, sy, sw, sh = 0, 0, img.width, img.height
  local src = o.src
  if type(src) == "table" then
    if src.x then sx, sy, sw, sh = src.x, src.y, src.w, src.h else sx, sy, sw, sh = table.unpack(src, 1, 4) end
  end
  local turn = int(o.rotate, 0) % 360
  if turn ~= 0 and turn ~= 180 then return nil, "invalid_argument" end
  N.blit(x, y, int(o.w, sw), int(o.h, sh), img.bits, img.width, img.height, sx, sy, sw, sh,
    o.invert and true or false, turn == 180)
  return true
end

local function new_image(w, h, bits)
  local img = { width = w, height = h, bits = bits }
  function img:release()
    self.bits = nil
    return true
  end
  return img
end

ctx.image = {
  -- JPEG or PNG bytes to a dithered black and white image
  decode = function(_, bytes, o)
    o = o or NONE
    local w, h, bits = N.decode_image(bytes, int(o.max_w, ctx.screen.width), int(o.max_h, ctx.screen.height))
    if not w then return nil, "decode_failed" end
    return new_image(w, h, bits)
  end,
}

ctx.qr = {
  -- size: the largest side in pixels. Every module gets the same whole number of them.
  encode = function(_, text, o)
    local side, bits = N.qr(tostring(text), int(o and o.size, 0))
    if not side then return nil, "limit_exceeded" end
    return new_image(side, side, bits)
  end,
}

-- Apps ask for the same picture on every frame, so the last few stay decoded.
local MAX_PACKAGE_IMAGES = 6
local package_images, package_order = {}, {}
function ctx.package:image(name)
  local img = package_images[name]
  if img then return img end
  local base = type(name) == "string" and package_path("assets/" .. name)
  if not base then return nil, "invalid_argument" end
  local bytes
  for _, ext in ipairs({ ".png", ".jpg", ".jpeg" }) do
    if N.exists(base .. ext) then bytes = N.read(base .. ext) break end
  end
  if not bytes then return nil, "not_found" end
  local w, h, bits = N.decode_image(bytes, 1024, 1024)
  if not w then return nil, "decode_failed" end
  img = new_image(w, h, bits)
  function img:release() return true end  -- stays drawable, as on Licorice
  package_images[name] = img
  package_order[#package_order + 1] = name
  if #package_order > MAX_PACKAGE_IMAGES then package_images[table.remove(package_order, 1)] = nil end
  return img
end

-- text entry -------------------------------------------------------------------

local text_fn
ctx.input = {
  pointer = false,
  keys = { back = true, ok = true, left = true, right = true, up = true, down = true },
  text = function(_, o, fn)
    if text_fn then return nil, "busy" end
    text_fn = fn
    N.ask_text(tostring(o.title or ""), tostring(o.text or ""), o.secret and true or false, int(o.max_bytes, 256))
    return true
  end,
}

function on_text_input(text)
  local fn = text_fn
  text_fn = nil
  if fn then fn(ctx, text) end
  ctx:invalidate("full")
end

-- dialogs ----------------------------------------------------------------------

local dialog      -- the open question
local toast_text  -- the message shown for a moment
ctx.dialog = {}

function ctx.dialog:confirm(o, fn)
  if type(o) ~= "table" or type(fn) ~= "function" then error("confirm needs a table and a function", 2) end
  if dialog or text_fn then return nil, "busy" end
  dialog = { title = tostring(o.title or ""), text = tostring(o.message or o.text or ""), yes = true, fn = fn }
  ctx:invalidate()
  return true
end

local TOAST_MS = 2500
function ctx.dialog:toast(s)
  local mine = { text = tostring(s) }
  toast_text = mine
  ctx:invalidate()
  ctx:after(TOAST_MS, function()
    if toast_text == mine then
      toast_text = nil
      ctx:invalidate()
    end
  end)
  return true
end

local function dialog_button(button)
  if button == "confirm" or button == "back" then
    local d = dialog
    dialog = nil
    d.fn(ctx, button == "confirm" and d.yes)
  else
    dialog.yes = not dialog.yes
  end
  ctx:invalidate()
end

local function box(x, y, w, h)
  g:rect(x, y, w, h, { fill = true, color = 0, radius = 12 })
  g:rect(x, y, w, h, { line_width = 3, radius = 12 })
end

local function draw_overlays()
  local W, H, PAD = ctx.screen.width, ctx.screen.height, 24
  if dialog then
    local title, body = font(29), font(25)
    local w = W - PAD * 2
    local inner = w - PAD * 2
    local bold = { font = title, bold = true, overflow = "ellipsis" }
    local plain = { font = body, overflow = "ellipsis" }
    local _, title_h = title:layout(dialog.title, inner, title.line_height * 2, bold)
    local _, text_h = body:layout(dialog.text, inner, H // 2, plain)
    local BUTTON = 56
    local h = PAD * 4 + title_h + text_h + BUTTON
    local x, y = PAD, (H - h) // 2
    box(x, y, w, h)
    g:text_box(x + PAD, y + PAD, inner, title_h, dialog.title, bold)
    g:text_box(x + PAD, y + PAD * 2 + title_h, inner, text_h, dialog.text, plain)
    local by, bw = y + h - PAD - BUTTON, (inner - PAD) // 2
    for i, label in ipairs({ N.str_no, N.str_yes }) do
      local bx, on = x + PAD + (i - 1) * (bw + PAD), dialog.yes == (i == 2)
      g:rect(bx, by, bw, BUTTON, { fill = on, radius = 10, line_width = 2 })
      g:text(bx + bw // 2, by + BUTTON // 2, label,
        { font = body, bold = on, align = "center", valign = "middle", color = on and 0 or 15 })
    end
  elseif toast_text then
    local f = font(25)
    local o = { font = f, align = "center", overflow = "ellipsis" }
    local _, h = f:layout(toast_text.text, W - PAD * 4, f.line_height * 3, o)
    local y = H - h - PAD * 5
    box(PAD, y, W - PAD * 2, h + PAD)
    g:text_box(PAD * 2, y + PAD // 2, W - PAD * 4, h, toast_text.text, o)
  end
end

-- network ----------------------------------------------------------------------

if http then
  local MAX_BODY = 128 * 1024
  local job          -- one request at a time, as on Licorice
  local asked = false
  local last_key

  local function finish(j, res)
    if job == j then job = nil end
    if not j.cancelled then j.fn(ctx, res) end
  end

  local function no_network() return { ok = false, status = 0, err = "no_network", headers = {} } end

  local function send(j)
    local r = j.req
    local opts = { headers = r.headers, timeout_ms = int(r.timeout_ms, 15000), max_size = MAX_BODY }
    local function done(res)
      local out = { ok = res.ok, status = res.status, headers = res.headers, body = res.body, bytes = #res.body }
      if not res.ok then
        smudge.log("net: " .. tostring(res.error))
        out.body, out.bytes, out.err = nil, nil, "io_error"
      elseif res.truncated then
        out.err = "limit_exceeded"
      end
      if r.save then
        out.saved = false
        if res.ok and not res.truncated and res.status >= 200 and res.status < 300 then
          local saved, err = r.save.store:write(r.save.name, res.body)
          out.saved, out.err, out.body = saved or false, err, ""
        end
      end
      finish(j, out)
    end
    if r.method == "POST" then return http.post(r.url, r.body or "", opts, done) end
    return http.get(r.url, opts, done)
  end

  ctx.net = {
    request = function(_, req, fn)
      local method = req.method or "GET"
      if method ~= "GET" and method ~= "POST" then return nil, "unsupported" end
      local save
      if req.save then
        local to = req.save.to == "files" and ctx.files or req.save.to == "storage" and ctx.storage
        if not to or type(req.save.name) ~= "string" then return nil, "invalid_argument" end
        save = { store = to, name = req.save.name }
      end
      if job or http.busy() then return nil, "busy" end
      local j = { req = { url = req.url, method = method, body = req.body, headers = req.headers,
        timeout_ms = req.timeout_ms, save = save }, fn = fn }
      function j:cancel() self.cancelled = true return true end
      job = j
      if wifi.is_connected() then
        if not send(j) then job = nil return nil, "busy" end
      elseif not asked or (last_key and now() - last_key < 3000) then
        -- The Wi-Fi screen opens for the first request and after a key press,
        -- never for an app's background refresh.
        asked, j.waiting = true, true
        wifi.connect()
      else
        ctx:after(0, function() finish(j, no_network()) end)
      end
      return j
    end,
    keep_wifi = function() return true end,
  }

  function on_wifi(connected)
    local j = job
    if not (j and j.waiting) then return end
    j.waiting = nil
    if not (connected and send(j)) then finish(j, no_network()) end
    ctx:invalidate("full")
  end

  ctx.net_key = function() last_key = now() end
end
local note_key = ctx.net_key or function() end
ctx.net_key = nil

-- the app's environment --------------------------------------------------------

for _, k in ipairs({ "assert", "error", "ipairs", "next", "pairs", "pcall", "xpcall", "select", "tonumber", "tostring",
  "type", "rawequal", "rawget", "rawlen", "rawset", "setmetatable", "getmetatable", "string", "table", "math", "utf8",
  "coroutine" }) do
  app[k] = _G[k]
end
app._G = app
app.ctx = ctx

local loaded = {}
function app.require(name)
  if loaded[name] ~= nil then return loaded[name] end
  if type(name) ~= "string" or name:find("..", 1, true) or not name:match("^[%w_.-]+$") then
    error("module '" .. tostring(name) .. "' not found", 2)
  end
  local fn, err = N.load(N.app_dir .. "/" .. name:gsub("%.", "/") .. ".lua", app)
  if not fn then error("module '" .. name .. "': " .. tostring(err), 2) end
  local v = fn(name)
  if v == nil then v = true end
  loaded[name] = v
  return v
end

-- callbacks --------------------------------------------------------------------

function on_init()
  if app.on_load then app.on_load(ctx) end
  if app.on_resume then app.on_resume(ctx) end
end

function on_update()
  run_timers()
  if awake and now() - awake >= 0 then ctx.device:keep_awake(0) end
end

function on_draw()
  partials = own_full and 0 or partials + 1
  own_full = false
  smudge.clear()
  if app.on_draw then app.on_draw(ctx, g) end
  draw_overlays()
end

local KEYS = { back = "back", confirm = "ok", left = "left", right = "right", up = "up", down = "down",
  page_back = "up", page_forward = "down" }

function on_button(button)
  local key = KEYS[button]
  if not key then return end
  note_key()
  if dialog then return dialog_button(button) end
  local used = false
  -- The firmware reports a press when the button is let go; apps expect both.
  for _, phase in ipairs({ "down", "up" }) do
    if app.on_input and app.on_input(ctx, { type = "key", key = key, phase = phase }) then used = true end
  end
  if key == "back" and not used then smudge.exit() end
end

function on_exit()
  if app.on_leave then app.on_leave(ctx) end
  ctx:save_state()
end

local entry = manifest.entry or "index.lua"
local main, err = N.load(package_path(entry) or "", app)
if not main then error(err, 0) end
main()
)INKAPP"
