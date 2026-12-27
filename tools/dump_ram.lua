-- For BizHawk: writes the work RAM after every frame of the movie that is playing.
-- 1. Open the ROM and the .bk2 made by "mos export", stop at frame 0 (Movie, Play from Beginning, pause).
-- 2. Tools, Lua Console, open this file, then let the movie play to its end.
-- 3. ./mos compare NAME RUN ram.dump     (the file is in the folder BizHawk was started from)
-- Or in one line: EmuHawkMono.sh --movie=run.bk2 --lua=dump_ram.lua game.nes   (tested with BizHawk 2.11.1)
local file = assert(io.open("ram.dump", "wb"))
memory.usememorydomain("RAM")
local first = emu.framecount()
if first ~= 0 then console.log("Start this script at frame 0, not at frame " .. first) end
while movie.isloaded() and emu.framecount() < movie.length() do
  emu.frameadvance()
  local part = {}
  for a = 0, 0x7FF do part[#part + 1] = string.char(memory.readbyte(a)) end
  file:write(table.concat(part))
end
file:close()
console.log("ram.dump is ready")
