-- Retail gap of battle_formula_apply_weapon_element (QUIRKS.md): the weapon
-- element path (a weapon's strike, Throw, Holy Sword, Mighty Sword) never
-- tests Oil, so a fire weapon deals its plain damage and leaves the Oil on.
-- Gariland has no Oil, so calls make it at one stop of BATTLE's thread_yield,
-- from the AI stop of an Auto-battle turn on Gariland's real route (the
-- new-game save): with a stored 50 HP damage marked as HP damage and a fire
-- weapon element on unit slot 0 (the action's target and its result record),
-- battle_formula_apply_weapon_element runs, then
-- battle_formula_apply_elemental_absorption, the step every caller runs after
-- it; without Oil, with Oil, with Oil and a fire weakness, and with Oil and
-- fire absorbed. The scenario reads the HP damage, the HP healing, whether
-- Oil is marked for removal and the action's type; the unit, its result
-- record, the current ability and the two action pointers are put back after
-- the last call. On the original the damage is 50, 50 and 100 and the
-- healing 50, with Oil never marked; on the Developer's Cut 50, 100 and 200
-- and the healing 100, with Oil marked in every case that has it. The type
-- ends as HP damage (0x80) or HP healing (0x40) on both discs.
local bit = require('bit')
local e = emulator
local BUTTON = e.BUTTON

-- The Auto-battle menu rows; the unit, a unit record's bytes, its current
-- Oil byte and bit and the Oil byte of the statuses inflicted on it, its
-- elemental affinities (absorb, null, half, weak, strengthen) and its result
-- record (bytes, hit, HP damage, HP healing, Oil's removal byte, type); the
-- current ability's bytes and the weapon's element; fire; HP damage as a
-- type; the offset of thread_yield's second instruction.
local AUTO_BATTLE = { { row = 4, name = 'Auto-battle' }, { menu = 1, row = 3, name = 'Save fading life' } }
local UNIT, STATS_BYTES = 0, 448
local CURRENT_OIL, OIL_BIT, INFLICTED_OIL = 0x05a, 0x80, 0x1bd
local AFFINITIES, AFFINITY_COUNT, ABSORB, WEAK = 0x06d, 5, 0, 3
local ACTION, ACTION_BYTES, HIT, HP_DAMAGE, HP_HEALING, REMOVAL_OIL, TYPE = 0x18c, 0x2c, 0x00, 0x04, 0x06, 0x22, 0x25
local ABILITY_BYTES, WEAPON_ELEMENT = 80, 0x44
local FIRE, TYPE_HP_DAMAGE = 0x80, 0x80
local YIELD_SECOND_INSTRUCTION = 4

local anchor = e.symbol('battle', 'thread_yield')
local element = e.symbol('battle', 'battle_formula_apply_weapon_element')
local absorption = e.symbol('battle', 'battle_formula_apply_elemental_absorption')
local report = e.symbol('main', 'main_system_handle_error')

local values = { calls_returned = 0 }
local saved
local stats, ability, targetPointer, dataPointer

local cases = {
    { name = 'no_oil', oil = false },
    { name = 'oil', oil = true },
    { name = 'oil_weak', oil = true, affinity = WEAK },
    { name = 'oil_absorb', oil = true, affinity = ABSORB },
}

local function readBytes(at, count)
    local bytes = {}
    for i = 0, count - 1 do bytes[i] = e.read8(at + i) end
    return bytes
end

local function writeBytes(at, bytes, count)
    for i = 0, count - 1 do e.write8(at + i, bytes[i]) end
end

local function save()
    stats = e.address('battle', 'g_battle_unit_stats') + STATS_BYTES * UNIT
    ability = e.address('battle', 'g_battle_action_current_ability')
    targetPointer = e.address('battle', 'g_battle_action_target')
    dataPointer = e.address('battle', 'g_battle_action_target_data')
    saved = { stats = readBytes(stats, STATS_BYTES), ability = readBytes(ability, ABILITY_BYTES),
              target = e.read32(targetPointer), data = e.read32(dataPointer) }
end

local calls = {}
for index, case in ipairs(cases) do
    calls[#calls + 1] = { target = element, label = case.name,
        args = function()
            if not saved then save() end
            for _, at in ipairs({ CURRENT_OIL, INFLICTED_OIL }) do
                local oil = e.read8(stats + at)
                e.write8(stats + at, case.oil and bit.bor(oil, OIL_BIT) or bit.band(oil, bit.bnot(OIL_BIT)))
            end
            for i = 0, AFFINITY_COUNT - 1 do e.write8(stats + AFFINITIES + i, 0) end
            if case.affinity then e.write8(stats + AFFINITIES + case.affinity, FIRE) end
            for i = 0, ACTION_BYTES - 1 do e.write8(stats + ACTION + i, 0) end
            e.write8(stats + ACTION + HIT, 1)
            e.write16(stats + ACTION + HP_DAMAGE, 50)
            e.write8(stats + ACTION + TYPE, TYPE_HP_DAMAGE)
            e.write8(ability + WEAPON_ELEMENT, FIRE)
            e.write32(targetPointer, stats)
            e.write32(dataPointer, stats + ACTION)
            return {}
        end,
        done = function(result)
            if result.returned then values.calls_returned = values.calls_returned + 1 end
        end }
    calls[#calls + 1] = { target = absorption, label = case.name .. ' absorption',
        args = {},
        done = function(result)
            if result.returned then values.calls_returned = values.calls_returned + 1 end
            local removed = bit.band(e.read8(stats + ACTION + REMOVAL_OIL), OIL_BIT) ~= 0 and 1 or 0
            values[case.name] = string.format('%d %d %d 0x%02x', e.signed16(e.read16(stats + ACTION + HP_DAMAGE)),
                e.signed16(e.read16(stats + ACTION + HP_HEALING)), removed, e.read8(stats + ACTION + TYPE))
            if index == #cases then
                writeBytes(stats, saved.stats, STATS_BYTES)
                writeBytes(ability, saved.ability, ABILITY_BYTES)
                e.write32(targetPointer, saved.target)
                e.write32(dataPointer, saved.data)
            end
        end }
end

return {
    why = 'Oil never doubles a fire weapon\'s damage (direct calls: Gariland has no Oil)',
    save = { file = 'smoke-new-game.mcd', sha256 = '02203c586fc996bd3c3dfa1fb07bb6e0025cb590b69b59dae955fc3b098c47e3' },
    setup = e.join(e.continueFromTitle(), {
        { module = 'event-attack', name = 'attack_deploy_run_screen', label = 'overlay menu ATTACK.OUT deployment',
          before = { BUTTON.CIRCLE }, budget = 9000, shot = 90 },
        { module = 'battle', name = 'battle_ai_load_ability_entry', label = 'the AI considers an ability',
          before = { BUTTON.CIRCLE }, budget = 40000, shot = 1, start = function()
              e.startDeployment()
              e.playTurns(AUTO_BATTLE)
          end },
    }),
    trigger = {
        e.call({ label = 'fire weapon on Oil', anchor = anchor, calls = calls,
            guards = { { address = anchor.address + YIELD_SECOND_INSTRUCTION, limit = 0, label = 'wait' },
                       { address = report.address, limit = 0, label = 'error report' } } }),
    },
    check = function() return values end,
    expect = {
        original = { no_oil = '50 0 0 0x80', oil = '50 0 0 0x80', oil_weak = '100 0 0 0x80',
                     oil_absorb = '0 50 0 0x40', calls_returned = 8 },
        dc = { no_oil = '50 0 0 0x80', oil = '100 0 1 0x80', oil_weak = '200 0 1 0x80',
               oil_absorb = '0 100 1 0x40', calls_returned = 8 },
    },
}
