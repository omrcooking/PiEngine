-- SDL3 + PhysX Vehicle / Input controller attached to '{{ENTITY}}'

function on_start(me)
    log("Vehicle/input script started on " .. me)
end

function on_update(dt, me)
    local throttle = input_throttle()
    local brake = input_brake()
    local steer = input_steer()
    local hb = input_handbrake()
    vehicle_drive(me, throttle, brake, steer, hb)
    -- Fallback movement if entity is a non-vehicle rigid body:
    if throttle > 0.05 then
        entity_force(me, 0.0, 0.0, throttle * 15.0)
    end
end
