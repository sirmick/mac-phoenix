-- license:BSD-3-Clause
-- The 68k core patches in this directory, shown on MAME's own macqd700
-- (68040; ROM sets macqd700 and adbmodem). After the ROM has booted, a
-- program in RAM takes over: VBR -> a table whose handlers store the
-- vector offset at $110024, then one test, then a loop. The script reads
-- the result, prints PASS or FAIL, and exits.
--
--   M68K_TEST=pcrel|fmovecr|etox|fscc mame macqd700 -video none -sound none \
--       -nothrottle -skip_gameinfo -autoboot_script m68k_fixes.lua
--
-- Unpatched: pcrel FAIL (D0 = 00AA1234), fmovecr and fscc end MAME with
-- a fatal error, etox never returns (not even to SIGTERM).

local tests = {
  -- moveq #0,d0 ; move.w ($100101,pc),d0 ; move.l d0,$110000
  -- word at the odd address $100101 is $1234 (bytes AA 12 34 55 at $100100)
  pcrel = { code = { 0x7000, 0x303A, 0x00F3, 0x23C0, 0x0011, 0x0000 },
            check = function(m) local v = m:read_u32(0x110000)
              return v == 0x00001234, string.format("D0 = %08X (want 00001234)", v) end },
  -- fmovecr #$01,fp1 ; fmove.x fp1,$110010  (offset $01 is undefined)
  fmovecr = { code = { 0xF200, 0x5C81, 0xF239, 0x6880, 0x0011, 0x0010 },
            check = function(m) local a, b, c = m:read_u32(0x110010), m:read_u32(0x110014), m:read_u32(0x110018)
              return a == 0 and b == 0 and c == 0,
                     string.format("FP1 = %08X %08X %08X (want +0.0, as the 68040 FPSP)", a, b, c) end },
  -- fmove.l #$10,fpcr (round to zero) ; fmove.s #1e30,fp2 ; fetox fp2,fp3 ; fmove.x fp3,$110030
  etox = { code = { 0xF23C, 0x9000, 0x0000, 0x0010, 0xF23C, 0x4500, 0x7149, 0xF2CA,
                    0xF200, 0x0990, 0xF239, 0x6980, 0x0011, 0x0030 },
            check = function(m) local a, b, c = m:read_u32(0x110030), m:read_u32(0x110034), m:read_u32(0x110038)
              return a == 0x7FFE0000 and b == 0xFFFFFFFF and c == 0xFFFFFFFF,
                     string.format("FP3 = %08X %08X %08X (want 7FFE0000 FFFFFFFF FFFFFFFF, largest finite)", a, b, c) end },
  -- fscc d1 with predicate $20 (undefined)
  fscc = { code = { 0xF241, 0x0020 },
            check = function(m) local v = m:read_u16(0x110024)
              return v == 0x002C, string.format("exception frame vector offset = %04X (want 002C, F-line)", v) end },
}

local name = os.getenv("M68K_TEST")
local test = tests[name]
assert(test, "M68K_TEST=pcrel|fmovecr|etox|fscc")

local cpu = manager.machine.devices[":maincpu"]
local mem = cpu.spaces["program"]
local frames = 0

local function words(addr, w)
  for i, v in ipairs(w) do mem:write_u16(addr + 2 * (i - 1), v) end
end

sub = emu.add_machine_frame_notifier(function()
  frames = frames + 1
  if frames == 200 then
    for a = 0x110000, 0x11003F, 4 do mem:write_u32(a, 0xFFFFFFFF) end
    for v = 0, 255 do mem:write_u32(0x120000 + 4 * v, 0x100200) end
    -- handler: move.w 6(a7),$110024 ; bra.s *
    words(0x100200, { 0x33EF, 0x0006, 0x0011, 0x0024, 0x60FE })
    mem:write_u32(0x100100, 0xAA123455)
    -- lea $120000,a0 ; movec a0,vbr ; <test> ; bra.s *
    local code = { 0x41F9, 0x0012, 0x0000, 0x4E7B, 0x8801 }
    for _, v in ipairs(test.code) do code[#code + 1] = v end
    code[#code + 1] = 0x60FE
    words(0x100000, code)
    cpu.state["SR"].value = 0x2700
    cpu.state["PC"].value = 0x100000
  elseif frames == 260 then
    local ok, text = test.check(mem)
    print(string.format("m68k_fixes %s: %s  %s", name, ok and "PASS" or "FAIL", text))
    manager.machine:exit()
  end
end)
