-- IlaMED: log every write to the Namco WSG of a MAME machine (Pac-Man, Galaga, Dig Dug, Bosconian, Mappy, Grobda...)
-- with its exact time, plus the sound enable latch, the waveform PROM, the commands of the 52XX (speech samples) and
-- of the 54XX (noise), the 52XX's sample ROM and (optional) the sound requests.
-- Run by tools/wsg/capture.sh. Environment:
--   OUT   log file                     SECS  seconds recorded after START (default 60)
--   COIN  frame of the coin (def. 1200)  START frame of "1 Player Start" (def. COIN + 60; 0 = no coin, no start)
--   FIRE  frames between two presses of the fire button during the game (0 = never; the 54XX's shots)
--   CMDTAP  "cpu:first-last" (hex): also log that CPU's writes there as "C" lines (the game's sound requests)
--   MUTE  any of "wsg", "52", "54": that part is silenced in MAME's own WAV (its writes are still logged as written).
--         The game never reads them back, so a run with MUTE is the same run (capture.sh checks it)
--   MAP52 "a=b,c=d" (hex): the 52XX gets sample b where the game asks for a (to hear samples the run does not ask for)
--   KEEP54 "1", "2" or "5": the 54XX plays only that sound type (A, B, C: its commands 1x, 2x, 5x); the other two
--         types' play commands become 00 (nothing), their parameters still reach it. One run per type gives each
--         type's sound alone (they overlap in the game: Bosconian starts A and B together)
-- Log lines: "H board clock voices game", "P i byte" (PROM), "W s atto board_offset data", "E s atto 0|1" (enable),
--            "N s atto 52|54 data" (a byte the 52XX / 54XX receives), "R52 size", "Q offset hex..." (the 52XX ROM),
--            "C s atto addr data", "F frame s atto" (every 60th frame), "X s atto" (end).
local m = manager.machine
local out = io.open(os.getenv("OUT") or "wsg.log", "w")
local secs = tonumber(os.getenv("SECS") or "60")
local coin = tonumber(os.getenv("COIN") or "") or 1200
local start = tonumber(os.getenv("START") or "") or (coin > 0 and coin + 60 or 0)
local fire = tonumber(os.getenv("FIRE") or "") or 0
local mute = os.getenv("MUTE") or ""
local mute_wsg, mute52, mute54 = mute:find("wsg") ~= nil, mute:find("52") ~= nil, mute:find("54") ~= nil
local map52 = {}
for a, b in (os.getenv("MAP52") or ""):gmatch("(%x+)=(%x+)") do map52[tonumber(a, 16)] = tonumber(b, 16) end
local keep54 = tonumber(os.getenv("KEEP54") or "")
local par54 = 0            -- parameter bytes the 54XX still waits for (3x, 4x: 4; 6x: 5)
local src = m.system.source_file or ""
local function T() local t = m.time; return string.format("%d %d", t.seconds, t.attoseconds) end
local function space(tag) local d = m.devices[tag]; return d and d.spaces["program"] end
taps = {}
local board, clock, voices
if src:find("pacman/pacman") then board, clock, voices = "pacman", 96000, 3
elseif src:find("namco/galaga") or src:find("namco/bosco") or src:find("namco/digdug") or src:find("namco/xevious") then
  board, clock, voices = "galaga", 96000, 3
elseif src:find("namco/mappy") then board, clock, voices = "15xx", 24000, 8
elseif src:find("namco/polepos") then board, clock, voices = "polepos", 0, 0     -- its WSG (stereo, 0x83C0) is not ours
else out:write("# unknown board ", src, "\n"); out:close(); m:exit(); return end
out:write(string.format("H %s %d %d %s\n", board, clock, voices, m.system.name))
local rg = m.memory.regions[":namco"]
if rg and voices > 0 then for i = 0, 255 do out:write(string.format("P %d %d\n", i, rg:read_u8(i) & 15)) end end
-- the WSG's volume registers, to silence it (MUTE=wsg)
local vol_reg = {}
if board == "pacman" or board == "galaga" then vol_reg = { [0x15] = 1, [0x1A] = 1, [0x1F] = 1 }
elseif board == "15xx" then for v = 0, 7 do vol_reg[v * 8 + 3] = 1 end end
local function W(base) return function(o, d, k)
  out:write("W ", T(), string.format(" %d %d\n", o - base, d & 255))
  if mute_wsg and vol_reg[o - base] then return d & 0xF0 end
end end
local function tap(tag, a, b, base, fn)
  local s = space(tag)
  if s then taps[#taps + 1] = s:install_write_tap(a, b, "wsg" .. #taps, fn or W(base)) end
end
if board == "pacman" then
  tap(":maincpu", 0x5040, 0x505f, 0x5040)
  tap(":maincpu", 0x5001, 0x5001, 0, function(o, d, k) out:write("E ", T(), string.format(" %d\n", d & 1)) end)
elseif board == "galaga" then
  for _, c in ipairs({":maincpu", ":sub", ":sub2"}) do tap(c, 0x6800, 0x681f, 0x6800) end
elseif board == "15xx" then
  tap(":sub", 0x0000, 0x003f, 0x0000); tap(":maincpu", 0x4000, 0x403f, 0x4000)
  local function en(o, d, k) out:write("E ", T(), string.format(" %d\n", o & 1)) end
  tap(":maincpu", 0x5006, 0x5007, 0, en); tap(":sub", 0x2006, 0x2007, 0, en)
end
-- The 52XX and the 54XX hear the CPU through a 06XX: a write to its control byte (base + 0x100) selects the chips
-- (bits 0-3) and the direction (bit 4 = read); a data write (base) then goes to every chip selected.
-- bosco: 06xx_0 on the main CPU (54XX = bit 3), 06xx_1 on the second (52XX = bit 1); galaga, xevious: one 06XX on the
-- main CPU (54XX = bit 3); polepos: one 06XX at 0x9000 (mirrored up to 0x9FFF; 52XX = bit 2, 54XX = bit 3)
local function n06(cpu, base, last, sel)
  local s = space(cpu)
  if not s then return end
  local ctl = 0
  taps[#taps + 1] = s:install_write_tap(base, last, "n06" .. #taps, function(o, d, k)
    if (o & 0x100) ~= 0 then ctl = d; return end
    if (ctl & 0x10) ~= 0 then return end
    local data, changed = d & 255, nil
    for bit, chip in pairs(sel) do
      if (ctl & (1 << bit)) ~= 0 and m.devices[":" .. chip .. "xx"] then
        local nd = data
        if chip == "52" and map52[data & 15] then nd = (data & 0xF0) | map52[data & 15] end
        if chip == "54" then
          local hi = data >> 4
          if par54 > 0 then par54 = par54 - 1
          elseif hi == 3 or hi == 4 then par54 = 4
          elseif hi == 6 then par54 = 5
          elseif keep54 and (hi == 1 or hi == 2 or hi == 5) and hi ~= keep54 then nd = 0 end
        end
        out:write("N ", T(), string.format(" %s %d\n", chip, chip == "54" and data or nd))   -- the 54XX: as the game wrote it
        if (chip == "52" and mute52) or (chip == "54" and mute54) then changed = 0
        elseif nd ~= data then changed = nd end
      end
    end
    return changed
  end)
end
if m.system.name:find("^bosco") then
  n06(":maincpu", 0x7000, 0x71ff, { [3] = "54" }); n06(":sub", 0x9000, 0x91ff, { [1] = "52" })
elseif board == "galaga" then n06(":maincpu", 0x7000, 0x71ff, { [3] = "54" })
elseif board == "polepos" then n06(":maincpu", 0x9000, 0x9fff, { [2] = "52", [3] = "54" }) end
local r52 = m.memory.regions[":52xx"]
if r52 then
  out:write(string.format("R52 %d\n", r52.size))
  for a = 0, r52.size - 1, 32 do
    local h = {}
    for i = a, math.min(a + 31, r52.size - 1) do h[#h + 1] = string.format("%02x", r52:read_u8(i)) end
    out:write(string.format("Q %d %s\n", a, table.concat(h)))
  end
end
local ct = os.getenv("CMDTAP")
if ct and ct ~= "" then
  local cpu, a, b = ct:match("([^:]+):(%x+)-(%x+)")
  if cpu then tap(":" .. cpu, tonumber(a, 16), tonumber(b, 16), 0,
      function(o, d, k) out:write("C ", T(), string.format(" %04x %02x\n", o, d & 255)) end) end
end
local function field(name)
  for _, p in pairs(m.ioport.ports) do for n, f in pairs(p.fields) do if n == name then return f end end end
end
local fcoin, fstart, ffire = field("Coin 1"), field("1 Player Start"), field("P1 Button 1")
local fr, stop = 0, nil
emu.register_frame_done(function()
  fr = fr + 1
  if fr % 60 == 0 then out:write(string.format("F %d ", fr), T(), "\n") end
  if start > 0 then
    if fr == coin and fcoin then fcoin:set_value(1) elseif fr == coin + 6 and fcoin then fcoin:set_value(0) end
    if fr == start and fstart then fstart:set_value(1); out:write("S ", T(), "\n") elseif fr == start + 6 and fstart then fstart:set_value(0) end
    if fire > 0 and ffire and fr > start + 60 then
      local k = (fr - start) % fire
      if k == 0 then ffire:set_value(1) elseif k == 3 then ffire:set_value(0) end
    end
  end
  if fr == math.max(start, 1) then stop = m.time.seconds + m.time.attoseconds / 1e18 + secs end
  if stop and m.time.seconds + m.time.attoseconds / 1e18 > stop then out:write("X ", T(), "\n"); out:close(); m:exit() end
end)
