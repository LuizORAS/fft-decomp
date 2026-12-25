-- The PCSX-Redux run behind `make trace`: one of tools/smoke.lua's sessions,
-- recorded for the native port's comparison with the emulator. The emulator
-- ran each session byte for byte the same way every time it was measured, and
-- make trace's report fails on a trace that differs from the last one of the
-- same disc and emulator, so a trace stands for the run: what the game's RAM
-- held at each of its waits for the vertical blank, the calls the port also
-- makes and what the pad, the CD's polls and VSync returned, and where each
-- interrupt landed between two waits.
--
-- tools/emulator.sh loads tools/emulator.lua, tools/smoke.lua and this file,
-- and starts a session with -exec "trace_run([[DIR]], 'SESSION')". Besides
-- the smoke's files the run writes two into DIR.
--
-- events.txt holds one event a line, in the order the emulator ran them, the
-- first character its kind. An address or a word is hex, any other number
-- decimal; CYCLES is the emulator's count of CPU cycles, CALLER the return
-- address of a call, EPC the address an interrupt stopped.
--
--   # fft-trace 2 SESSION          the first line
--   W N MODE CALLER VCOUNT CYCLES  the game's Nth wait, VSync(0) or VSync(n > 1), begins: ram.bin's record N
--   w VALUE CYCLES                 the wait returns VALUE, the horizontal blanks since the previous wait
--   O VALUE CALLER                 VSync(1) returns VALUE, the horizontal blanks since the last wait (the AI's
--                                  and the world map route's budget)
--   N VALUE CALLER                 the game's VSync(-1) returns VALUE, the vertical blanks so far
--   B EPC CYCLES                   a vertical blank; the game's callback, once installed, calls rand once
--   S EPC CYCLES                   a tick of the sound driver (root counter 2, 240 a second)
--   Q CYCLES                       the SPU's event
--   R CALLER                       the game calls rand (the vertical blank's own calls are no lines)
--   Z SEED CALLER                  the game calls srand
--   P VALUE                        PadRead returns VALUE
--   A NAME CALLER                  the game calls the sound driver's entry NAME
--   C NAME A0 A1 CALLER [BYTES]    the game's CD command begins (CdRead, CdRead2, CdControl, CdControlF,
--                                  CdControlB), with the three parameter bytes A1 points to for a CdControl,
--                                  or its StUnSetRing, which takes the drive's callbacks from the stream (A0
--                                  and A1 0): a sector that came before it ran StCdInterrupt
--   c INTR CYCLES                  CdRead's callback takes a sector (cb_read)
--   T CALLER CYCLES                StCdInterrupt runs: the stream takes a sector, or puts one off while the
--                                  movie's MDEC output runs, and the MDEC callback (the game's CALLER, not the
--                                  CD's interrupt in the library) takes it
--   r VALUE                        the call of the last A or C line returns VALUE (v0, whatever the function
--                                  returns); the lines between came during the call
--   y NAME VALUE CALLER            the game's CdSync, CdReady or CdReadSync returns VALUE
--   G VALUE                        StGetNext returns VALUE
--   K CYCLES                       the opening movie's MDEC output callback
--   E FRAMES WAITS                 the last line: the run's vertical blanks and waits
--
-- The libraries' own calls (LIBCD's commands and polls inside CdRead or
-- CdReadSync, its and LIBGPU's VSync(-1) for time-outs) are no lines: the
-- port's libraries make other calls inside, or none.
--
-- ram.bin holds one record a wait, in little-endian words: 'FRAM'
-- (0x4d415246), N, the count of words after these three, then runs of
-- (address, count, count words) of the RAM (0x80000000, 2 MiB) and the
-- scratchpad (0x1f800000, 1 KiB) that changed since the previous record. The
-- first record holds every word that is not zero.
--
-- An interrupt lies between two lines of events.txt: what the port can count
-- places it there (a blank by the game's rand calls before it, a tick by the
-- driver calls, a sector by the CD polls), and EPC says where it stopped; a
-- tick inside a driver call has no such place.

local ffi = require('ffi')
local bit = require('bit')

local e = emulator
local run = e.run

local TRACE_VERSION = 2
-- Each library routine's jr ra, past its entry: the libraries' code is the
-- same on every disc.
local RETURNS = { VSync = 0x140, PadRead = 0x28, CdReadSync = 0xc4, CdSync = 0x18, CdReady = 0x18, StGetNext = 0xbc }
local JR_RA = 0x03e00008
-- The sound driver's entries the game's code calls (src/ outside src/lib/);
-- tools/trace_test.go keeps the list in step.
local DRIVER_ENTRIES = {
    'suzuki_smd_create_music', 'suzuki_smd_is_music_playing', 'suzuki_smd_reset_music', 'suzuki_smd_set_balance_shift',
    'suzuki_smd_set_music_volume', 'suzuki_smd_set_pitch_shift', 'suzuki_smd_set_tempo_scale', 'suzuki_smd_stop_music',
    'suzuki_smd_unload_music', 'suzuki_sound_append_resource', 'suzuki_sound_get_type', 'suzuki_sound_init',
    'suzuki_sound_load_waveset', 'suzuki_sound_play_2_sfx', 'suzuki_sound_play_4_sfx',
    'suzuki_sound_play_background_sfx', 'suzuki_sound_play_direct_sfx', 'suzuki_sound_play_sfx',
    'suzuki_sound_put_type', 'suzuki_sound_quit', 'suzuki_sound_remove_resource', 'suzuki_sound_set_cd_volume',
    'suzuki_sound_set_master_volume', 'suzuki_sound_set_sfx_volume', 'suzuki_sound_set_type',
    'suzuki_sound_stop_all_sfx', 'suzuki_sound_stop_sfx_channels',
}
-- The game's LIBCD calls written as C lines.
local CD_COMMANDS = { 'CdRead', 'CdRead2', 'CdControl', 'CdControlF', 'CdControlB', 'StUnSetRing' }

local RAM_WORDS = 0x200000 / 4
local SCRATCH_WORDS = 0x400 / 4

local trace = { waits = 0, frames = 0, lines = {}, count = 0 }

local cycles = function() return -1 end
if PCSX.getCPUCycles then cycles = function() return tonumber(PCSX.getCPUCycles()) end end

local function flush()
    if trace.count > 0 then
        trace.events:write(table.concat(trace.lines, '\n', 1, trace.count), '\n')
        trace.count = 0
    end
end

local function put(format, ...)
    trace.count = trace.count + 1
    trace.lines[trace.count] = string.format(format, ...)
    if trace.count >= 4096 then flush() end
end

-- RAM

local ram = ffi.cast('uint32_t*', PCSX.getMemPtr())
local scratch = ffi.cast('uint32_t*', PCSX.getScratchPtr())
local ramShadow = ffi.new('uint32_t[?]', RAM_WORDS)
local scratchShadow = ffi.new('uint32_t[?]', SCRATCH_WORDS)
local record = ffi.new('uint32_t[?]', 3 + 2 * (RAM_WORDS + SCRATCH_WORDS))

-- Append the runs of live that differ from shadow to the record at n, and
-- bring shadow up to date.
local function changedRuns(live, shadow, words, base, n)
    local i = 0
    while i < words do
        if live[i] ~= shadow[i] then
            local header = n
            local start = i
            n = n + 2
            while i < words and live[i] ~= shadow[i] do
                record[n] = live[i]
                shadow[i] = live[i]
                n = n + 1
                i = i + 1
            end
            record[header] = base + 4 * start
            record[header + 1] = i - start
        else
            i = i + 1
        end
    end
    return n
end

local function writeRecord(wait)
    local n = changedRuns(ram, ramShadow, RAM_WORDS, 0x80000000, 3)
    n = changedRuns(scratch, scratchShadow, SCRATCH_WORDS, 0x1f800000, n)
    record[0] = 0x4d415246
    record[1] = wait
    record[2] = n - 3
    trace.ram:write(ffi.string(record, 4 * n))
end

-- Hooks

local signed = function(value) return bit.tobit(tonumber(value)) end
local function regs() return PCSX.getRegisters().GPR.n end
local function epc() return tonumber(PCSX.getRegisters().CP0.r[14]) end

-- Break at address for the whole run; body(registers) writes the events.
local function at(address, label, body)
    local hit = function()
        if run.finished then return false end
        local ok, err = pcall(body, regs())
        if not ok then
            e.finish(3, 'trace error in ' .. label .. ': ' .. tostring(err))
            return false
        end
        return true
    end
    table.insert(trace.hooks, PCSX.addBreakpoint(address, 'Exec', 4, 'trace ' .. label, hit))
end

-- Break at a library routine's jr ra, checked the first time it runs.
local function atReturn(name, body)
    local address = e.address('main', name) + RETURNS[name]
    local checked = false
    at(address, name .. ' return', function(r)
        if not checked then
            if e.read32(address) ~= JR_RA then error(string.format('no jr ra at %s+0x%x', name, RETURNS[name])) end
            checked = true
        end
        body(r)
    end)
end

-- The end of the MAIN function at address: the next function's address.
local function functionEnd(address)
    local finish = 0xffffffff
    for _, found in pairs(run.names.main) do
        if found.code and found.address > address and found.address < finish then finish = found.address end
    end
    return finish
end

-- The return of a call written at its entry (A, C): r VALUE where it comes
-- back, from a breakpoint at its return address that writes it once after
-- each call. Each return address keeps its one breakpoint: a breakpoint
-- for each call ran out of the callbacks PCSX-Redux's Lua holds in the
-- new-game session.
local returns = {}
local function returnAt(address)
    local pending = returns[address]
    if not pending then
        pending = { call = false }
        returns[address] = pending
        table.insert(trace.hooks, PCSX.addBreakpoint(address, 'Exec', 4, 'trace return', function()
            if run.finished or not pending.call then return true end
            pending.call = false
            local ok, err = pcall(function() put('r %d', signed(regs().v0)) end)
            if not ok then e.finish(3, 'trace error in a return: ' .. tostring(err)) end
            return true
        end))
    end
    pending.call = true
end

local function range(first, past) return { e.address('main', first), e.address('main', past) } end
local function inside(span, address) return address >= span[1] and address < span[2] end

local function arm()
    trace.hooks = {}
    -- MAIN's Psy-Q libraries (LIBSPU's SpuInit to LIBCARD's end) and the sound
    -- driver (to SpuInit), whose own calls are no lines.
    local libraries = range('SpuInit', 'g_psyq_card_restore_template')
    local driver = range('suzuki_smd_create_music', 'SpuInit')
    local vblankCallback = e.address('main', 'main_system_handle_vsync_callback')
    local vblank = { vblankCallback, functionEnd(vblankCallback) }
    local vcount = e.address('main', 'Vcount')

    -- VSync: each call pushes what its return writes, so a call nested in an
    -- interrupt (a library's VSync(-1)) pairs with its own return.
    local calls = {}
    at(e.address('main', 'VSync'), 'VSync', function(r)
        local mode, caller = signed(r.a0), tonumber(r.ra)
        local call = { mode = mode, caller = caller }
        if mode == 0 or mode > 1 then
            trace.waits = trace.waits + 1
            writeRecord(trace.waits)
            put('W %d %d %08x %d %d', trace.waits, mode, caller, e.read32(vcount), cycles())
        elseif mode < 0 and inside(libraries, caller) then
            call.quiet = true
        end
        table.insert(calls, call)
    end)
    atReturn('VSync', function(r)
        local call = table.remove(calls)
        if not call or call.quiet then return end
        local value = signed(r.v0)
        if call.mode == 1 then
            put('O %d %08x', value, call.caller)
        elseif call.mode < 0 then
            put('N %d %08x', value, call.caller)
        else
            put('w %d %d', value, cycles())
        end
    end)

    at(e.address('main', 'trapIntrVSync'), 'vertical blank', function()
        trace.frames = trace.frames + 1
        put('B %08x %d', epc(), cycles())
    end)
    at(e.address('main', 'suzuki_sound_root_counter_2_handler'), 'sound tick', function()
        put('S %08x %d', epc(), cycles())
    end)
    at(e.address('main', 'suzuki_sound_spu_event_handler'), 'SPU event', function() put('Q %d', cycles()) end)

    at(e.address('main', 'rand'), 'rand', function(r)
        local caller = tonumber(r.ra)
        if not inside(vblank, caller) then put('R %08x', caller) end
    end)
    at(e.address('main', 'srand'), 'srand', function(r) put('Z %08x %08x', tonumber(r.a0), tonumber(r.ra)) end)
    atReturn('PadRead', function(r) put('P %08x', tonumber(r.v0)) end)

    for _, name in ipairs(DRIVER_ENTRIES) do
        at(e.address('main', name), name, function(r)
            local caller = tonumber(r.ra)
            if not inside(driver, caller) then
                put('A %s %08x', name, caller)
                returnAt(caller)
            end
        end)
    end

    for _, name in ipairs(CD_COMMANDS) do
        local control = name:sub(1, 9) == 'CdControl'
        at(e.address('main', name), name, function(r)
            local caller = tonumber(r.ra)
            if inside(libraries, caller) then return end
            local a0, a1 = tonumber(r.a0), tonumber(r.a1)
            if name == 'StUnSetRing' then a0, a1 = 0, 0 end
            local bytes = ''
            if control and a1 >= 0x80000000 and a1 < 0x80200000 then
                bytes = string.format(' %02x%02x%02x', e.read8(a1), e.read8(a1 + 1), e.read8(a1 + 2))
            end
            put('C %s %x %08x %08x%s', name, a0, a1, caller, bytes)
            returnAt(caller)
        end)
    end
    at(e.address('main', 'cb_read'), 'cb_read', function(r) put('c %d %d', tonumber(r.a0), cycles()) end)
    at(e.address('main', 'StCdInterrupt'), 'StCdInterrupt', function(r) put('T %08x %d', tonumber(r.ra), cycles()) end)
    -- A poll pushes its caller, as VSync does: LIBCD's CdReadSync and
    -- StCdInterrupt call CdReady inside.
    for _, name in ipairs({ 'CdSync', 'CdReady', 'CdReadSync' }) do
        local callers = {}
        at(e.address('main', name), name, function(r) table.insert(callers, tonumber(r.ra)) end)
        atReturn(name, function(r)
            local caller = table.remove(callers)
            if caller and not inside(libraries, caller) then put('y %s %d %08x', name, signed(r.v0), caller) end
        end)
    end
    atReturn('StGetNext', function(r) put('G %d', signed(r.v0)) end)

    local mdec = e.symbol('opening', 'open_movie_handle_mdec_output_slice')
    at(mdec.address, 'MDEC output', function()
        if e.resident(mdec) then put('K %d', cycles()) end
    end)
end

local function close()
    put('E %d %d', trace.frames, trace.waits)
    flush()
    trace.events:close()
    trace.ram:close()
end

function trace_run(dir, session)
    e.start(dir, 'trace', function()
        trace.events = assert(io.open(dir .. '/events.txt', 'wb'))
        trace.ram = assert(io.open(dir .. '/ram.bin', 'wb'))
        trace.events:setvbuf('full', 1048576)
        trace.ram:setvbuf('full', 1048576)
        put('# fft-trace %d %s', TRACE_VERSION, session)
        e.atFinish(close)
        arm()
        smoke_session(session)
    end)
end
