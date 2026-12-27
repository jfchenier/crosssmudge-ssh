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
  function s:write(name, data)
    local p = path(name)
    if not p or type(data) ~= "string" then return nil, "invalid_argument" end
    if #data > 262144 then return nil, "limit_exceeded" end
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
ctx.files = store(N.files_dir, function(n)
  return #n <= 128 and not n:find('[/\\:*?"<>|~%c]') and n:sub(1, 1) ~= "."
end)
ctx.files.path = N.files_dir

local function package_path(name)
  if type(name) ~= "string" or name == "" or name:find("..", 1, true) or name:find("[\\%c]") then return nil end
  return N.app_dir .. "/" .. name
end
ctx.package = {
  read = function(_, name)
    local p = package_path(name)
    if not p then return nil, "invalid_argument" end
    local data = N.read(p)
    if not data then return nil, "not_found" end
    return data
  end,
  exists = function(_, name)
    local p = package_path(name)
    return p ~= nil and N.exists(p)
  end,
}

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

-- device -----------------------------------------------------------------------

ctx.api = "2.33"
ctx.capabilities = { image_decode = true }
ctx.device = {
  name = "book",
  model = smudge.get_device():lower():gsub("^xteink ", ""):gsub(" ", "_"),
  firmware = "CrossSmudge " .. smudge.version(),
  battery = function() return smudge.get_battery() end,
}
local function log(_, ...)
  local p = table.pack(...)
  for i = 1, p.n do p[i] = tostring(p[i]) end
  smudge.log(table.concat(p, " "))
end
ctx.log = { info = log, warn = log, error = log }
ctx.gc = function() end
function ctx:quit() smudge.exit() end

ctx.clock = {
  now = function()
    local d = smudge.get_date()
    return { valid = d.valid, year = d.year, month = d.month, day = d.day, hour = d.hour, minute = d.min,
      second = d.sec, weekday = d.wday - 1, offset_minutes = d.offset_minutes }
  end,
  millis = function() return now() end,
}

do
  local w, h = smudge.get_bounds()
  ctx.screen = { width = w, height = h, orientation = "portrait", gray_levels = 2 }
end

-- fonts ------------------------------------------------------------------------

local fonts = {}
local function font(px)
  px = math.max(8, math.min(96, int(px, 24)))
  local f = fonts[px]
  if not f then
    f = { px = px, line_height = (px * 6 + 2) // 5 }
    function f:measure(s, o) return N.measure(tostring(s), px, o and o.bold and true or false) end
    fonts[px] = f
  end
  return f
end
ctx.fonts = {
  small = font(20), medium = font(24), large = font(32),
  size = function(_, px) return font(px) end,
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

function g:text(x, y, s, o)
  o = o or NONE
  local f, bold = o.font or ctx.fonts.medium, o.bold and true or false
  s = tostring(s)
  if o.align == "center" then x = x - f:measure(s, o) // 2
  elseif o.align == "right" then x = x - f:measure(s, o) end
  if o.valign == "middle" then y = y - f.line_height // 2
  elseif o.valign == "bottom" then y = y - f.line_height
  elseif o.valign == "baseline" then y = y - N.ascent(f.px, f.line_height) end
  N.text(x, y, s, f.px, f.line_height, bold, ink(o))
  return true
end

function g:image(img, x, y, o)
  if type(img) ~= "table" or not img.bits then return nil, "invalid_argument" end
  N.blit(x, y, img.width, img.height, img.bits, o and o.invert and true or false)
  return true
end

ctx.image = {
  -- JPEG or PNG bytes to a dithered black and white image
  decode = function(_, bytes, o)
    o = o or NONE
    local w, h, bits = N.decode_image(bytes, int(o.max_w, ctx.screen.width), int(o.max_h, ctx.screen.height))
    if not w then return nil, "decode_failed" end
    return { width = w, height = h, bits = bits, release = function() return true end }
  end,
}

-- text entry -------------------------------------------------------------------

local text_fn
ctx.input = {
  pointer = false,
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

  local function send(j)
    local r = j.req
    local opts = { headers = r.headers, timeout_ms = int(r.timeout_ms, 15000), max_size = MAX_BODY }
    local function done(res)
      local out = { ok = res.ok and not res.truncated, body = res.body, headers = {} }
      if res.ok then out.status = res.status end
      if res.truncated then out.err = "too_large" elseif not res.ok then out.err = "network" end
      if not res.ok then smudge.log("net: " .. tostring(res.error)) end
      finish(j, out)
    end
    if r.method == "POST" then return http.post(r.url, r.body or "", opts, done) end
    return http.get(r.url, opts, done)
  end

  ctx.net = {
    request = function(_, req, fn)
      local method = req.method or "GET"
      if method ~= "GET" and method ~= "POST" then return nil, "unsupported" end
      if job or http.busy() then return nil, "busy" end
      local j = { req = { url = req.url, method = method, body = req.body, headers = req.headers,
        timeout_ms = req.timeout_ms }, fn = fn }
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
        ctx:after(0, function() finish(j, { ok = false, err = "wifi", headers = {} }) end)
      end
      return j
    end,
    keep_wifi = function() return true end,
  }

  function on_wifi(connected)
    local j = job
    if not (j and j.waiting) then return end
    j.waiting = nil
    if not (connected and send(j)) then finish(j, { ok = false, err = "wifi", headers = {} }) end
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

function on_update() run_timers() end

function on_draw()
  partials = own_full and 0 or partials + 1
  own_full = false
  smudge.clear()
  if app.on_draw then app.on_draw(ctx, g) end
end

local KEYS = { back = "back", confirm = "ok", left = "left", right = "right", up = "up", down = "down",
  page_back = "up", page_forward = "down" }

function on_button(button)
  local key = KEYS[button]
  if not key then return end
  note_key()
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
