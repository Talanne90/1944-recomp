-- Referencia cuadro a cuadro para el runtime nativo (requiere -debug).
-- En cada entrada a la IRQ de vblank (0x652) guarda registros + RAM de juego (bloques 4KB que cambiaron).
-- Ademas registra cada lectura del 68000 a puertos de E/S (controles, EEPROM, etc.) para reproducirlas igual.
-- Env: CAPDIR. Salida: ref.bin, io_reads.txt ("cuadro direccion valor mascara"), DONE.
local m = manager.machine; local cpu = m.devices[":maincpu"]; local sp = cpu.spaces["program"]; local dbg = cpu.debug
local OUT = os.getenv("CAPDIR") or "."
local REG = {{0x660000, 0x4000}, {0x900000, 0x30000}, {0xFF0000, 0x10000}, {0x700000, 0x2000}, {0x708000, 0x2000}}  -- objram al final: buffers reales (shares), porque 0x700000 es solo escritura para read_range
local BLK = 4096
local function rd(a)  -- objram: read_range en 0x700000 devuelve 0 en MAME (solo escritura); se lee el share fisico
  if a < 0x700000 or a >= 0x710000 then return sp:read_range(a, a + BLK - 1, 8) end
  local sh = manager.machine.memory.shares[a < 0x708000 and ":objram1" or ":objram2"]
  local o, t = a & 0x1FFF, {}
  for i = 0, BLK - 1 do t[#t + 1] = string.char(sh:read_u8(o + i)) end
  return table.concat(t)
end
local out = io.open(OUT .. "/ref.bin", "wb"); local io_out = io.open(OUT .. "/io_reads.txt", "w")
local frame, prev = 0, {}
local function A(i) local st = cpu.state; if i < 7 then return st["A" .. i].value end; return (st["A7"] or st["SP"] or st["SSP"]).value end

tap = sp:install_read_tap(0x800000, 0x8fffff, "ioref", function(off, data, mask)
  io_out:write(string.format("%d %06X %04X %04X\n", frame, off, data, mask))
end)
tap2 = sp:install_read_tap(0x400000, 0x40000f, "outref", function(off, data, mask)
  io_out:write(string.format("%d %06X %04X %04X\n", frame, off, data, mask))
end)

local per = emu.register_periodic(function()
  if m.debugger.execution_state ~= "stop" then return end
  if cpu.state["CURPC"].value == 0x652 then
    local parts = {string.pack("<I4I4", 0x31464552, frame)}
    for i = 0, 7 do parts[#parts + 1] = string.pack("<I4", cpu.state["D" .. i].value) end
    for i = 0, 7 do parts[#parts + 1] = string.pack("<I4", A(i)) end
    parts[#parts + 1] = string.pack("<I4", cpu.state["SR"].value)
    local bi = 0
    for _, g in ipairs(REG) do
      for a = g[1], g[1] + g[2] - 1, BLK do
        bi = bi + 1; local b = rd(a)
        if prev[bi] == b then parts[#parts + 1] = "\0" else parts[#parts + 1] = "\1" .. b; prev[bi] = b end
      end
    end
    out:write(table.concat(parts))
    frame = frame + 1
  end
  m.debugger.execution_state = "run"
end)

local started = false
emu.register_frame_done(function()
  if not started then
    started = true; dbg:bpset(0x652, "1", "")
    -- RAM compartida con el Z80: el runtime no tiene Z80, asi que en verificacion se reproducen estas lecturas.
    -- (los taps instalados al cargar el script no disparan; hay que instalarlos en el primer cuadro)
    tap3 = sp:install_read_tap(0x618000, 0x619fff, "z80ref", function(off, data, mask)
      io_out:write(string.format("%d %06X %04X %04X\n", frame, off, data, mask))
    end)
  end
end)

emu.add_machine_stop_notifier(function()
  out:close(); io_out:close()
  local o = io.open(OUT .. "/DONE", "w"); o:write(frame); o:close()
end)
