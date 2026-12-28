-- On-demand mission train example using GetTrainConfigs, CanCreateMissionTrain,
-- CreateMissionTrain, TriggerTrainWhistle, DeleteMissionTrain and the World Mechanism
-- drawbridge natives (DoesWorldMechanismExist, GetWorldMechanismBool, SendWorldMechanismSignal).

local DOOR_MAPS = {
    [0x0D9CA116D9C1B64A] = { -- metrotrain2: 12 sliding leaves (3 double doors left, 3 right)
        left  = { 0, 18, 6, 8, 1, 16 },
        right = { 2, 19, 9, 11, 3, 17 },
        all   = { 0, 1, 2, 3, 6, 8, 9, 11, 16, 17, 18, 19 },
    },
    [0xB93E52D4DD9036FF] = { left = { 0 }, right = { 2 }, all = { 0, 2 } },          -- train (AML 205)
    [0x2B33B0680B745963] = { left = { 0, 6 }, right = { 2, 7 }, all = { 0, 2, 6, 7 } }, -- traincar2
    [0x9C1EF98E53D915CF] = { left = { 2 }, right = { 2 }, all = { 2 } },              -- freight
}

local PRESETS = {
    metro = {
        model = 0x0D9CA116D9C1B64A, -- metrotrain2
        pos = vector3(-1597.5, -162.8, 13.7), -- Vice City Central elevated Metro platform
        heading = 3.79,
        doorY = 6.3,
        maxSpeed = 24.0,
        maxRev = 8.0,
        accel = 1.35,
        brake = 2.1,
        ebrake = 4.2,
        coast = 0.12,
    },
    amloco = {
        model = 0xB93E52D4DD9036FF, -- train (AML 205 + traincar2)
        pos = vector3(-1588.5, -126.8, 2.7), -- Vice City Central ground platform
        heading = 3.71,
        doorY = 5.5,
        maxSpeed = 30.0,
        maxRev = 8.0,
        accel = 0.95,
        brake = 1.6,
        ebrake = 3.2,
        coast = 0.08,
    },
    freight = {
        model = 0x9C1EF98E53D915CF, -- freight + freightcar
        pos = vector3(-1588.5, -126.8, 2.7),
        heading = 3.71,
        doorY = 5.0,
        maxSpeed = 20.0,
        maxRev = 6.0,
        accel = 0.60,
        brake = 1.2,
        ebrake = 2.5,
        coast = 0.06,
    },
}

local RAIL_DRAWBRIDGES = {
    { id = 0xB2ED84E8, x = -6822.1, y =  728.3, z = 12.0, defaultOpen = true  }, -- Capri Bay
    { id = 0x57E79191, x = -2145.9, y = 1016.7, z =  7.9, defaultOpen = true  }, -- VC West River
    { id = 0xB1633872, x = -1951.2, y = 1121.1, z =  8.3, defaultOpen = false }, -- VC East River
    { id = 0x4EE751FD, x =  -930.0, y = 2141.6, z =  5.2, defaultOpen = false }, -- Little River
    { id = 0x05690190, x = -7114.6, y = 4360.2, z = 11.4, defaultOpen = false }, -- Gowing
    { id = 0x2FC68E18, x = -6559.6, y = 4987.6, z =  6.8, defaultOpen = false }, -- Port Gellhorn North
}
local BRIDGE_SIG_LOWER, BRIDGE_SIG_RAISE, BRIDGE_SIG_RESUME = 0xE37BBD98, 0xC33AC5E1, 0x48192D9A
local BRIDGE_FLAG_CLOSED, BRIDGE_FLAG_CLOSING, BRIDGE_FLAG_PAUSED = 0xEF209E99, 0x7724DA2C, 0x3B1FA8DF

local active = nil -- { train, cars, speed, preset, doorsLeft, doorsRight, brakeLatched, gasLatched }
local keys = { accel = false, brake = false, ebrake = false }

local function collectCarriages(train)
    local cars = {}
    for i = 0, 20 do
        local car = GetTrainCarriage(train, i)
        if not car or car == 0 or not DoesEntityExist(car) then break end
        cars[#cars + 1] = car
    end
    if #cars == 0 then cars[1] = train end
    return cars
end

local function sideForCar(ref, car, side)
    if side == 'all' or not ref or car == ref or not DoesEntityExist(ref) then return side end
    local r0 = GetEntityCoords(ref, false)
    local rR = GetOffsetFromEntityInWorldCoords(ref, 1.0, 0.0, 0.0)
    local c0 = GetEntityCoords(car, false)
    local cR = GetOffsetFromEntityInWorldCoords(car, 1.0, 0.0, 0.0)
    -- Married-pair carriages (e.g. metrotrain2 [0->][<-1][2->][<-3]) face 180 deg opposite.
    if ((rR.x - r0.x) * (cR.x - c0.x) + (rR.y - r0.y) * (cR.y - c0.y)) < 0.0 then
        return (side == 'left') and 'right' or 'left'
    end
    return side
end

local function setSideDoors(cars, side, open)
    local ref = (cars and cars[1] and DoesEntityExist(cars[1])) and cars[1] or nil
    for _, car in ipairs(cars) do
        if DoesEntityExist(car) then
            local map = DOOR_MAPS[GetEntityModel(car)]
            local carSide = sideForCar(ref, car, side)
            local list = (map and (map[carSide] or map.all)) or { 0, 1, 2, 3, 6, 7, 8, 9, 11, 16, 17, 18, 19 }
            for _, door in ipairs(list) do
                if open then
                    SetVehicleDoorOpen(car, door, false, false)
                else
                    SetVehicleDoorShut(car, door, false)
                end
            end
        end
    end
end

local function toggleDoors(side)
    if not active or not DoesEntityExist(active.train) then return end
    if not IsPedInVehicle(PlayerPedId(), active.train, false) then return end
    if math.abs(active.speed) > 0.6 then return end
    if side == 'left' then
        active.doorsLeft = not active.doorsLeft
        setSideDoors(active.cars, 'left', active.doorsLeft)
    elseif side == 'right' then
        active.doorsRight = not active.doorsRight
        setSideDoors(active.cars, 'right', active.doorsRight)
    else
        local want = not (active.doorsLeft or active.doorsRight)
        active.doorsLeft, active.doorsRight = want, want
        setSideDoors(active.cars, 'all', want)
    end
end

local function releaseAutoDrawbridges()
    if not (DoesWorldMechanismExist and SendWorldMechanismSignal) then return end
    for _, b in ipairs(RAIL_DRAWBRIDGES) do
        if b.autoLowered then
            b.autoLowered, b.lowerCmdAt = false, nil
            if b.defaultOpen and DoesWorldMechanismExist(b.id) then
                SendWorldMechanismSignal(b.id, BRIDGE_SIG_RAISE)
            end
        end
    end
end

local function cleanupTrain(canWait)
    releaseAutoDrawbridges()
    if not active then return end
    local train = active.train
    active = nil
    local ped = PlayerPedId()
    if train and train ~= 0 and DoesEntityExist(train) then
        if IsPedInVehicle(ped, train, false) then
            TaskLeaveVehicle(ped, train, 16, 0, 0, 0)
            if canWait then Wait(150) end
        end
        DeleteMissionTrain(train)
    end
end

local function findConfigByLeadModel(modelKey)
    for _, cfg in ipairs(GetTrainConfigs()) do
        if cfg.model == modelKey then return cfg end
    end
    return nil
end

local function findPlatformSpot(train, preferSide, doorY)
    local hp = GetEntityCoords(train, false)
    if not hp then return nil, nil end
    local y = doorY or 6.3
    local order = (preferSide == 'right') and { 'right', 'left' } or { 'left', 'right' }
    for _, side in ipairs(order) do
        local s = (side == 'left') and -1.0 or 1.0
        local wIn = GetOffsetFromEntityInWorldCoords(train, s * 3.2, y, 0.5)
        local wOut = GetOffsetFromEntityInWorldCoords(train, s * 4.1, y, 0.5)
        local okIn, gzIn = GetGroundZFor_3dCoord(wIn.x, wIn.y, hp.z + 3.5)
        local okOut, gzOut = GetGroundZFor_3dCoord(wOut.x, wOut.y, hp.z + 3.5)
        if okIn and gzIn and math.abs(gzIn - hp.z) < 2.2 and okOut and gzOut and math.abs(gzOut - hp.z) < 2.2 then
            return vector3(wIn.x, wIn.y, gzIn + 0.35), side
        end
    end
    return nil, nil
end

local function driveLoop(state)
    local lastMs = GetGameTimer()
    while active == state do
        Wait(0)
        local train = state.train
        if not DoesEntityExist(train) then
            active = nil
            return
        end

        local ped = PlayerPedId()
        if not IsPedInVehicle(ped, train, false) then
            state.speed = 0.0
            SetTrainCruiseSpeed(train, 0.0)
            SetTrainSpeed(train, 0.0)
            Wait(250)
        else
            local now = GetGameTimer()
            local dt = math.min(0.1, math.max(0.001, (now - lastMs) / 1000.0))
            lastMs = now

            -- Prevent native cab-closet exit; [F] toggles seat cleanly onto the platform.
            DisableControlAction(0, 'INPUT_VEH_EXIT', true)

            local p = state.preset
            local ud = GetControlNormal(0, 'INPUT_MOVE_UD')
            local gas = keys.accel or IsControlPressed(0, 'INPUT_VEH_ACCELERATE') or ud < -0.35
            local brk = keys.brake or IsControlPressed(0, 'INPUT_VEH_BRAKE') or ud > 0.35
            local ebrk = keys.ebrake or IsControlPressed(0, 'INPUT_VEH_HANDBRAKE')

            if not brk then state.brakeLatched = false end
            if not gas then state.gasLatched = false end

            if ebrk then
                local step = p.ebrake * dt
                state.speed = math.abs(state.speed) <= step and 0.0 or (state.speed + (state.speed > 0 and -step or step))
            elseif gas and not brk then
                if state.speed < 0.0 then
                    state.speed = math.min(0.0, state.speed + p.brake * dt)
                    if state.speed == 0.0 then state.gasLatched = true end
                elseif not state.gasLatched then
                    if (state.doorsLeft or state.doorsRight) and state.speed < 0.2 then
                        state.doorsLeft, state.doorsRight = false, false
                        setSideDoors(state.cars, 'all', false)
                    end
                    state.speed = math.min(p.maxSpeed, state.speed + p.accel * dt)
                end
            elseif brk and not gas then
                if state.speed > 0.0 then
                    state.speed = math.max(0.0, state.speed - p.brake * dt)
                    if state.speed == 0.0 then state.brakeLatched = true end
                elseif not state.brakeLatched then
                    if (state.doorsLeft or state.doorsRight) and state.speed > -0.2 then
                        state.doorsLeft, state.doorsRight = false, false
                        setSideDoors(state.cars, 'all', false)
                    end
                    state.speed = math.max(-p.maxRev, state.speed - (p.accel * 0.75) * dt)
                end
            else
                local drag = p.coast * dt
                state.speed = math.abs(state.speed) <= drag and 0.0 or (state.speed + (state.speed > 0 and -drag or drag))
            end

            SetTrainCruiseSpeed(train, state.speed)
            SetTrainSpeed(train, state.speed)
        end
    end
end

-- Keyboard mappings (avoid gamepad/layer action collisions and pause automatically during chat/NUI/F8).
RegisterCommand('+mtrain_accel', function() keys.accel = true end, false)
RegisterCommand('-mtrain_accel', function() keys.accel = false end, false)
RegisterKeyMapping('+mtrain_accel', 'Mission Train: Accelerate', 'keyboard', 'W')

RegisterCommand('+mtrain_brake', function() keys.brake = true end, false)
RegisterCommand('-mtrain_brake', function() keys.brake = false end, false)
RegisterKeyMapping('+mtrain_brake', 'Mission Train: Brake / Reverse', 'keyboard', 'S')

RegisterCommand('+mtrain_ebrake', function() keys.ebrake = true end, false)
RegisterCommand('-mtrain_ebrake', function() keys.ebrake = false end, false)
RegisterKeyMapping('+mtrain_ebrake', 'Mission Train: Emergency Brake', 'keyboard', 'SPACE')

RegisterCommand('mtrain_doors_l', function() toggleDoors('left') end, false)
RegisterKeyMapping('mtrain_doors_l', 'Mission Train: Left Doors', 'keyboard', 'Q')

RegisterCommand('mtrain_doors_r', function() toggleDoors('right') end, false)
RegisterKeyMapping('mtrain_doors_r', 'Mission Train: Right Doors', 'keyboard', 'E')

RegisterCommand('mtrain_doors_all', function() toggleDoors('all') end, false)
RegisterKeyMapping('mtrain_doors_all', 'Mission Train: All Doors', 'keyboard', 'G')

RegisterCommand('mtrain_whistle', function()
    if active and DoesEntityExist(active.train) and IsPedInVehicle(PlayerPedId(), active.train, false) then
        TriggerTrainWhistle(active.train, 0, true, false)
    end
end, false)
RegisterKeyMapping('mtrain_whistle', 'Mission Train: Whistle', 'keyboard', 'H')

RegisterCommand('mtrain_seat', function()
    if not active or not DoesEntityExist(active.train) then return end
    local ped = PlayerPedId()
    if IsPedInVehicle(ped, active.train, false) then
        if math.abs(active.speed) > 0.8 then return end
        local prefer = (active.doorsRight and not active.doorsLeft) and 'right' or 'left'
        local doorY = active.preset.doorY or 6.3
        local spot, side = findPlatformSpot(active.train, prefer, doorY)
        if side then
            setSideDoors(active.cars, side, true)
            if side == 'left' then active.doorsLeft = true else active.doorsRight = true end
        end
        TaskLeaveVehicle(ped, active.train, 16, 0, 0, 0)
        if spot then
            SetEntityCoordsNoOffset(ped, spot.x, spot.y, spot.z, false, false, false, 0.0)
            local doorW = GetOffsetFromEntityInWorldCoords(active.train, 0.0, doorY, 0.5)
            SetEntityHeading(ped, math.atan(-(spot.x - doorW.x), spot.y - doorW.y))
        end
    else
        local pPos = GetEntityCoords(ped, false)
        local tPos = GetEntityCoords(active.train, false)
        local d = math.sqrt((pPos.x - tPos.x)^2 + (pPos.y - tPos.y)^2 + (pPos.z - tPos.z)^2)
        if d < 15.0 then SetPedIntoVehicle(ped, active.train, -1) end
    end
end, false)
RegisterKeyMapping('mtrain_seat', 'Mission Train: Board / Exit Cab', 'keyboard', 'F')

RegisterCommand('trainconfigs', function()
    local cfgs = GetTrainConfigs()
    print(('[mission_train] %d train configs loaded:'):format(#cfgs))
    for _, cfg in ipairs(cfgs) do
        print(('  [%2d] hash=0x%08X cars=%2d speed=%4.1f lead=0x%016X'):format(
            cfg.index, cfg.hash, cfg.cars, cfg.speed, cfg.model
        ))
    end
end, false)

RegisterCommand('spawntrain', function(_, args)
    local arg = tostring(args[1] or 'metro'):lower()
    CreateThread(function()
        cleanupTrain(true)

        local preset = PRESETS[arg]
        local variation, pos, heading
        if preset then
            local cfg = findConfigByLeadModel(preset.model)
            if not cfg then
                print(('[mission_train] no train config found for preset "%s"'):format(arg))
                return
            end
            variation, pos, heading = cfg.hash, preset.pos, preset.heading

            local ped = PlayerPedId()
            RequestCollisionAtCoord(pos.x, pos.y, pos.z)
            SetEntityCoordsNoOffset(ped, pos.x, pos.y, pos.z + 2.5, false, false, false, 0.0)
            Wait(800)
        else
            preset = PRESETS.metro
            variation = tonumber(arg) or arg
            local ped = PlayerPedId()
            pos = GetEntityCoords(ped, false)
            heading = GetEntityHeading(ped) or 0.0
        end

        if type(variation) == 'number' and variation >= 256 and CanCreateMissionTrain then
            if not CanCreateMissionTrain(variation) then
                print(('[mission_train] train config 0x%08X cannot be created (unknown config or pool full)'):format(variation))
                return
            end
        end

        local train = CreateMissionTrain(variation, pos, true, heading, 0.0, false)
        if not train or train == 0 or not DoesEntityExist(train) then
            print('[mission_train] CreateMissionTrain failed — stand close to a rail track.')
            return
        end

        SetTrainStopsForStations(train, false)
        SetTrainCruiseSpeed(train, 0.0)
        SetTrainSpeed(train, 0.0)
        SetVehicleDoorsLocked(train, 1)

        local cars = collectCarriages(train)
        SetPedIntoVehicle(PlayerPedId(), train, -1)

        local state = {
            train = train,
            cars = cars,
            speed = 0.0,
            preset = preset,
            doorsLeft = false,
            doorsRight = false,
            brakeLatched = false,
            gasLatched = false,
        }
        active = state
        print(('[mission_train] spawned %s (%d carriages) — W/S drive, Space brake, Q/E/G doors L/R/All, H whistle, /deletetrain'):format(
            arg, #cars
        ))
        CreateThread(function() driveLoop(state) end)
    end)
end, false)

RegisterCommand('deletetrain', function()
    CreateThread(function()
        cleanupTrain(true)
        print('[mission_train] train deleted.')
    end)
end, false)

AddEventHandler('onClientResourceStop', function(res)
    if res == GetCurrentResourceName() then
        cleanupTrain(false)
    end
end)

-- Automatically lower approaching railroad drawbridges (~38 s lead for a ~31 s full cycle) for non-metro consists.
CreateThread(function()
    if not (DoesWorldMechanismExist and GetWorldMechanismBool and SendWorldMechanismSignal) then return end
    while true do
        Wait(150)
        local cars = {}
        if active and active.train and DoesEntityExist(active.train)
            and GetEntityModel(active.train) ~= 0x0D9CA116D9C1B64A then
            for _, car in ipairs(active.cars or {}) do
                if DoesEntityExist(car) then
                    cars[#cars + 1] = { pos = GetEntityCoords(car, false), vel = GetEntityVelocity(car) }
                end
            end
        end
        local now = GetGameTimer()
        for _, b in ipairs(RAIL_DRAWBRIDGES) do
            local wantLower = false
            for _, c in ipairs(cars) do
                local dx, dy, dz = b.x - c.pos.x, b.y - c.pos.y, b.z - c.pos.z
                local d2 = dx * dx + dy * dy + dz * dz
                if d2 <= 1150.0 * 1150.0 then
                    local d = math.sqrt(d2)
                    if d <= 160.0 then
                        wantLower = true
                        break
                    end
                    local approach = (dx * c.vel.x + dy * c.vel.y) / d
                    if approach > 0.5 and d <= math.max(420.0, math.min(1150.0, approach * 38.0)) then
                        wantLower = true
                        break
                    end
                end
            end
            if DoesWorldMechanismExist(b.id) then
                if wantLower then
                    local closed = GetWorldMechanismBool(b.id, BRIDGE_FLAG_CLOSED)
                    local closing = GetWorldMechanismBool(b.id, BRIDGE_FLAG_CLOSING)
                    local paused = GetWorldMechanismBool(b.id, BRIDGE_FLAG_PAUSED)
                    if not closed and (not closing or paused) and (not b.lowerCmdAt or (now - b.lowerCmdAt) > 5000) then
                        if paused then
                            SendWorldMechanismSignal(b.id, BRIDGE_SIG_RESUME)
                            Wait(50)
                        end
                        SendWorldMechanismSignal(b.id, BRIDGE_SIG_LOWER)
                        b.lowerCmdAt, b.autoLowered = now, true
                    end
                elseif b.autoLowered then
                    b.autoLowered, b.lowerCmdAt = false, nil
                    if b.defaultOpen then SendWorldMechanismSignal(b.id, BRIDGE_SIG_RAISE) end
                end
            end
        end
    end
end)
