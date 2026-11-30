-- The four books of treasures 17-20 (QUIRKS.md): g_wldcore_treasure_sound_novel_ids
-- names a sound novel only for treasure 31, so Triangle on these books opens
-- nothing. The Developer's Cut gives them novels 1-4, the Japanese novels on
-- the disc. This scenario takes the real route from the world map: a direct
-- call at the map cursor marks treasures 0-20 found (script_set_variable) and
-- the Treasure list's saved cursor is put on each book in turn; then world
-- menu, Brave Story, Treasure, the book, Triangle. On the original each book
-- stays on its page. On the Developer's Cut each opens its novel, read with
-- Circle taps until Start brings the Quit / Continue prompt; Quit returns to
-- the book with the place saved in the novel's MAIN record. Circle taps close
-- each book back to the list.
local e = emulator
local BUTTON = e.BUTTON
local BRAVE_STORY = { { menu = 4, row = 2, name = 'Brave Story' } }
local STACK_RECORD = 0x5c -- bytes per menu level record
local NOVEL_RECORD = 0x38 -- bytes per wldcore_sound_novel_record_t
local TREASURE_SLOT = 8 -- the Treasure list's entry of g_wldcore_menu_cursor_states
local FIRST_BOOK = 17
local values = {}

local anchor = e.symbol('wldcore', 'wldcore_menu_step_map_cursor_level')
local setVariable = e.symbol('world', 'script_set_variable')
local calls = {}
for i = 0, 20 do
    calls[#calls + 1] = { target = setVariable, args = { 0x321 + i, 1 }, label = 'treasure ' .. i }
end

-- The Treasure list opens on its saved cursor: put it on `row` (treasures 0-20
-- found, so row = treasure).
local function cursorOn(row)
    local cursor = e.address('wldcore', 'g_wldcore_menu_cursor_states') + 8 * TREASURE_SLOT
    e.write32(cursor, row)
    e.write32(cursor + 4, row)
end

-- Down taps until the Brave Story's selected row is the Treasure row (kind 5), then Circle.
local function toTreasureRow(passed)
    local tries = 0
    local function tick()
        tries = tries + 1
        if tries > 60 then return e.fail('no Treasure row in the Brave Story') end
        local depth = e.read32(e.address('wldcore', 'g_wldcore_menu_stack_depth'))
        local level
        for _, d in ipairs({ depth, depth - 1 }) do
            local rec = e.address('wldcore', 'g_wldcore_menu_stack_records') + STACK_RECORD * d
            local count = e.read32(rec + 0x30)
            if count > 0 and count <= 10 then
                for k = 0, count - 1 do
                    if e.read32(rec + 0x34 + 4 * k) == 5 then level = { rec = rec, row = k } end
                end
            end
        end
        if not level then
            e.run.timer = { at = e.run.frame + 10, call = tick }
            return
        end
        local selected = e.read32(level.rec + 0x1c)
        if selected == level.row then
            e.run.queue = { { BUTTON.CIRCLE, 20 } }
            e.run.timer = { at = e.run.frame + 22, call = passed }
            return
        end
        e.run.queue = { { selected < level.row and BUTTON.DOWN or BUTTON.UP, 16 } }
        e.run.timer = { at = e.run.frame + 18, call = tick }
    end
    tick()
end

-- The book's page: record which treasure its level holds (a0 of the step).
local function bookPage(k)
    return function(passed)
        e.breakAt(e.address('wldcore', 'wldcore_menu_step_treasure_detail_level'), 'book ' .. k, function()
            values['book_' .. k] = e.read32(tonumber(PCSX.getRegisters().GPR.n.a0))
            return false
        end)
        passed()
    end
end

-- Triangle on the book; 300 frames later, the novel it opened, or none.
local function triangle(k)
    return function(passed)
        local opened = false
        e.breakAt(e.address('wldcore', 'wldcore_menu_push_sound_novel_level'), 'novel ' .. k, function()
            opened = true
            return false
        end)
        e.run.queue = { { BUTTON.TRIANGLE, 20 } }
        e.run.timer = { at = e.run.frame + 300, call = function()
            values['novel_' .. k] = opened and e.read16(e.address('wldcore', 'g_wldcore_sound_novel_index')) or 'none'
            e.screenshot('triangle-' .. k)
            passed()
        end }
    end
end

-- In an open novel: Circle taps for 600 frames, then Start and Circle until
-- the Quit / Continue prompt, Quit, and the book again.
local function quit(k)
    return function(passed)
        if values['novel_' .. k] == 'none' then return passed() end
        e.run.pattern, e.run.stepStart = { BUTTON.CIRCLE }, e.run.frame
        e.run.timer = { at = e.run.frame + 600, call = function()
            e.run.pattern, e.run.stepStart = { BUTTON.START, BUTTON.CIRCLE }, e.run.frame
            e.breakAt(e.address('wldcore', 'wldcore_menu_step_sound_novel_quit_level'), 'quit prompt ' .. k, function()
                e.run.pattern = nil
                e.screenshot('quit-prompt-' .. k)
                e.run.queue = { { nil, 40 }, { BUTTON.CIRCLE, 20 } }
                e.breakAt(e.address('wldcore', 'wldcore_menu_step_treasure_detail_level'), 'book after Quit ' .. k,
                    function()
                        local record = e.address('main', 'g_main_sound_novel_records') + NOVEL_RECORD * k
                        values['saved_' .. k] = e.read16(record + 0x0e) ~= 0 and 'yes' or 'no'
                        passed()
                        return false
                    end)
                return false
            end)
        end }
    end
end

-- Circle taps page through the book's text and close it; the list opens on
-- the next book.
local function backToList(k)
    return function(passed)
        cursorOn(FIRST_BOOK + k + 1)
        e.run.pattern, e.run.stepStart = { BUTTON.CIRCLE }, e.run.frame
        e.breakAt(e.address('wldcore', 'wldcore_list_handle_treasures_input'), 'list after book ' .. k, function()
            e.run.pattern = nil
            passed()
            return false
        end)
    end
end

local trigger = {
    e.call({ label = 'treasures found', anchor = anchor, calls = calls }),
    { label = 'list cursor on the first book', start = function(passed)
          cursorOn(FIRST_BOOK)
          passed()
      end },
    { module = 'wldcore', name = 'wldcore_menu_handle_brave_story_input', label = 'Brave Story', before = {},
      budget = 6000, shot = 60, start = function() e.openWorldMenu(BRAVE_STORY) end },
    { label = 'settle', frames = 60 },
    { label = 'Treasure row', start = toTreasureRow },
}
for k = 0, 3 do
    trigger[#trigger + 1] = { label = 'watch book ' .. k, start = bookPage(k) }
    trigger[#trigger + 1] = { label = 'list ' .. k, frames = 60, after = { { BUTTON.CIRCLE, 20 } } }
    trigger[#trigger + 1] = { module = 'wldcore', name = 'wldcore_menu_step_treasure_detail_level',
        label = 'book ' .. (FIRST_BOOK + k), before = {}, budget = 900, shot = 90 }
    trigger[#trigger + 1] = { label = 'dissolve ' .. k, frames = 120 }
    trigger[#trigger + 1] = { label = 'Triangle ' .. k, start = triangle(k) }
    trigger[#trigger + 1] = { label = 'Quit ' .. k, start = quit(k) }
    trigger[#trigger + 1] = { label = 'back to the list ' .. k, start = backToList(k) }
end

local original, dc = {}, {}
for k = 0, 3 do
    original['book_' .. k], dc['book_' .. k] = FIRST_BOOK + k, FIRST_BOOK + k
    original['novel_' .. k], dc['novel_' .. k] = 'none', k
    dc['saved_' .. k] = 'yes'
end

return {
    why = 'Triangle on the books of treasures 17-20 opens their Japanese novels only in the Developer\'s Cut (real route)',
    save = { file = 'world-map.mcd', sha256 = 'adee3f05a445925002945e98791b6e8a461e5b3bc46ff28842c879f44243b945' },
    setup = e.join(e.continueFromTitle(), {
        { module = 'wldcore', name = 'wldcore_entrypoint', label = 'world map WLDCORE', before = { BUTTON.CIRCLE },
          budget = 6000, shot = 90 },
    }),
    trigger = trigger,
    check = function() return values end,
    expect = { original = original, dc = dc },
}
