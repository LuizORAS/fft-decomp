-- The Music Test (QUIRKS.md): step 5 of open_title_step_new_game_start opens
-- it, but nothing in the original sets step 5. The Developer's Cut sets it
-- after the name entry of a new game for the name "Music". This scenario
-- takes the real route: New Game, the name typed on the name entry's keyboard
-- (the cursor walked with the d-pad, Circle on each letter over "Ramza"), the
-- name confirmed. On the original the birthday screen follows. On the
-- Developer's Cut the Music Test opens: Circle plays entries 0, 29 and 95
-- (music 1, 30 and 96), each still playing about seven seconds later (the
-- idle step unloads a finished track), Select opens a comment, Cross stops
-- the track and Cross again returns to the title menu, and a new game started
-- from there reaches the birthday screen. The list spans the screen and its
-- titles (OPEN.LZW section 24, read here from RAM) are in English.
local e = emulator
local BUTTON = e.BUTTON
local values = {}
local RECORD = 100 -- bytes per controller record (open_controller_record_t)
local HANDLER = { [2] = 'title', [4] = 'new game', [5] = 'birthday', [7] = 'music test', [8] = 'message' }

-- The keyboard: row 0 holds the special keys, rows 1-8 the characters, 11 a row.
local KEYS = { M = { 2, 1 }, u = { 5, 9 }, s = { 5, 7 }, i = { 4, 8 }, c = { 4, 2 } }
local GLYPHS = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz'

local function index() return e.read32(e.address('opening', 'g_open_current_controller_index')) end
local function record(i) return e.address('opening', 'g_open_controller_records') + RECORD * i end
local function screen()
    local handler = e.read32(e.address('opening', 'g_open_controller_handler_indices') + 4 * (index() - 1))
    return HANDLER[handler] or tostring(handler)
end

-- Runs stages one after another: each queues its taps ({button, frames}),
-- waits `wait` frames, then runs `read`, if any.
local function stages(list, done)
    local k = 0
    local function nextStage()
        k = k + 1
        local stage = list[k]
        if not stage then return done() end
        e.run.queue = stage.queue or {}
        e.run.timer = { at = e.run.frame + stage.wait, call = function()
            if stage.read then stage.read() end
            nextStage()
        end }
    end
    nextStage()
end

local function taps(button, n)
    local out = {}
    for _ = 1, n do out[#out + 1] = { button, 30 } end
    return out
end

-- Walks the keyboard cursor to each letter of `text` and presses Circle on it.
local function typeName(text)
    return function(passed)
        local n, tries = 1, 0
        local function tick()
            if n > #text then
                local typed, address = {}, e.address('world', 'g_world_name_entry_text')
                for k = 0, 15 do
                    local byte = e.read8(address + k)
                    if byte == 0xfe then break end
                    typed[#typed + 1] = GLYPHS:sub(byte + 1, byte + 1)
                end
                values.typed = table.concat(typed)
                e.screenshot('typed')
                return passed()
            end
            tries = tries + 1
            if tries > 400 then return e.fail('the keyboard cursor did not reach ' .. text:sub(n, n)) end
            local row = e.read8(e.address('world', 'g_world_name_entry_list_cursor'))
            local column = e.read8(e.address('world', 'g_world_name_entry_cursor_index'))
            local key = KEYS[text:sub(n, n)]
            local button
            if row < key[1] then button = BUTTON.DOWN
            elseif row > key[1] then button = BUTTON.UP
            elseif column < key[2] then button = BUTTON.RIGHT
            elseif column > key[2] then button = BUTTON.LEFT
            else button = BUTTON.CIRCLE; n = n + 1 end
            e.run.queue = { { button, 12 } }
            e.run.timer = { at = e.run.frame + 14, call = tick }
        end
        tick()
    end
end

-- Entry k of the titles (text 0xC000 + k) as text: '#' for the note, '?' for
-- a glyph outside the digits and letters.
local function title(k)
    local p = e.read32(e.address('world', 'g_text_section_pointers') + 4 * 24)
    for _ = 1, k do
        while e.read8(p) ~= 0xfe do p = p + 1 end
        p = p + 1
    end
    local out = {}
    while e.read8(p) ~= 0xfe do
        local byte = e.read8(p)
        if byte == 0xb2 then
            out[#out + 1] = '#'
        elseif byte == 0xfa then
            out[#out + 1] = ' '
        elseif byte >= 0xd0 and byte <= 0xdf then
            out[#out + 1] = (byte == 0xd9 and e.read8(p + 1) == 0xb6) and '.' or '?'
            p = p + 1
        elseif byte < #GLYPHS then
            out[#out + 1] = GLYPHS:sub(byte + 1, byte + 1)
        else
            out[#out + 1] = '?'
        end
        p = p + 1
    end
    return table.concat(out)
end

local function readTrack(tag)
    return function()
        local r = record(index())
        values[tag .. '_music_id'] = e.read32(r)
        values[tag .. '_playing'] = e.read32(r + 8) ~= 0 and 1 or 0
        values[tag .. '_row'] = e.read16(e.address('opening', 'g_open_music_test_list_params') + 0x38)
        e.screenshot(tag)
    end
end

-- The Music Test, the way back to the title and a new game after it; only
-- when the name opened the Music Test.
local function musicTest(passed)
    if values.screen ~= 'music test' then return passed() end
    local nameEntry = e.symbol('world', 'world_name_run_entry_screen')
    local musicIndex
    -- From the title menu: Start taps up to the name entry, then the default
    -- name confirmed.
    local function newGame()
        e.run.pattern, e.run.stepStart = { BUTTON.START }, e.run.frame
        e.breakAt(nameEntry.address, 'new game name entry again', function()
            if not e.resident(nameEntry) then return true end
            e.run.pattern = nil
            stages({
                { wait = 40 },
                { queue = { { BUTTON.START, 60 } }, wait = 70 },
                { queue = { { BUTTON.CIRCLE, 12 } }, wait = 300, read = function()
                      values.next_new_game = screen()
                      e.screenshot('next-new-game')
                  end },
            }, passed)
            return false
        end)
    end
    stages({
        { wait = 120, read = function()
              values.list_width = e.read16(e.address('opening', 'g_open_music_test_list_params') + 0x0c)
              values.title_1, values.title_30, values.title_96 = title(0), title(29), title(95)
          end },
        { queue = { { BUTTON.CIRCLE, 12 } }, wait = 420, read = readTrack('first') },
        { queue = taps(BUTTON.DOWN, 29), wait = 29 * 30 + 60 },
        { queue = { { BUTTON.CIRCLE, 12 } }, wait = 420, read = readTrack('middle') },
        { queue = taps(BUTTON.DOWN, 66), wait = 66 * 30 + 60 },
        { queue = { { BUTTON.CIRCLE, 12 } }, wait = 420, read = function()
              readTrack('last')()
              musicIndex = index()
          end },
        { queue = { { BUTTON.SELECT, 12 } }, wait = 120, read = function()
              values.comment_open = index() == musicIndex + 1 and 1 or 0
              e.screenshot('comment')
          end },
        { queue = { { BUTTON.CIRCLE, 12 } }, wait = 90 },
    }, function()
        -- Cross closes the comment if still open, stops the track, then closes the list.
        local polls = 0
        e.run.pattern, e.run.stepStart = { BUTTON.CROSS }, e.run.frame
        local function poll()
            polls = polls + 1
            if screen() ~= 'title' and polls < 40 then
                e.run.timer = { at = e.run.frame + 30, call = poll }
                return
            end
            values.after_music_test = screen()
            e.screenshot('title')
            newGame()
        end
        e.run.timer = { at = e.run.frame + 30, call = poll }
    end)
end

return {
    why = 'the Music Test opens only in the Developer\'s Cut, for the name "Music" (real route)',
    save = { file = 'smoke-new-game.mcd', sha256 = '02203c586fc996bd3c3dfa1fb07bb6e0025cb590b69b59dae955fc3b098c47e3' },
    setup = {
        e.title(),
        { module = 'world', name = 'world_name_run_entry_screen', label = 'new game WORLD name entry run by OPEN',
          before = { BUTTON.START }, budget = 9000, shot = 60 },
    },
    trigger = {
        { label = 'keyboard ready', frames = 40 },
        { label = 'type Music', start = typeName('Music') },
        { module = 'world', name = 'world_name_run_confirmation_menu', label = 'name confirmation',
          before = { BUTTON.START }, budget = 900, shot = 30 },
        { label = 'confirm the name', frames = 1, after = { { BUTTON.CIRCLE, 12 } } },
        { label = 'after the name', frames = 300 },
        { label = 'read the screen', start = function(passed)
              values.screen = screen()
              e.screenshot('after-the-name')
              passed()
          end },
        { label = 'music test', start = musicTest },
    },
    check = function() return values end,
    expect = {
        original = { typed = 'Music', screen = 'birthday' },
        dc = { typed = 'Music', screen = 'music test', first_music_id = 1, first_playing = 1, first_row = 0,
            middle_music_id = 30, middle_playing = 1, middle_row = 29, last_music_id = 96, last_playing = 1,
            last_row = 95, comment_open = 1, after_music_test = 'title', next_new_game = 'birthday', list_width = 240,
            title_1 = '# 1 Daimyo Parade REZON', title_30 = '#30 Bear at Butcher REZON', title_96 = '#96 FearAfter myu' },
    },
}
