-- Rotate & Bob controller attached to '{{ENTITY}}'
local t = 0.0
local base_y = 1.5

function on_start(me)
    local _, y, _ = entity_get_pos(me)
    base_y = y
    log("Attached rotate/bob to " .. me)
end

function on_update(dt, me)
    t = t + dt
    local x, _, z = entity_get_pos(me)
    local rx, ry, rz = entity_get_rot(me)
    entity_set_pos(me, x, base_y + math.sin(t * 2.4) * 0.35, z)
    entity_set_rot(me, rx, ry + 75.0 * dt, rz)
end
