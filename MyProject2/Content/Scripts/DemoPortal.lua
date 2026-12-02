local portals = {
    Hecarim = { x = 49700, y = 49700, floor = 5891, destination = "PortalEmberVault" },
    VaultTraveler = { x = 0, y = 0, floor = 0, destination = "HecarimTerrainDemo" },
}

local chargeDuration = 1.0
local charge = 0.0
local requested = false
local voxelLimbs
local stridePhase = 0.0

function BeginPlay()
    if obj.Name == "VaultTraveler" then
        voxelLimbs = {
            { joint = GetComponentByName("VoxelLeftArm"), swing = -1 },
            { joint = GetComponentByName("VoxelRightArm"), swing = 1 },
            { joint = GetComponentByName("VoxelLeftLeg"), swing = 1 },
            { joint = GetComponentByName("VoxelRightLeg"), swing = -1 },
        }
    end
end

local function updateVoxelStride(deltaTime)
    local velocity = obj.Velocity
    local speed = math.sqrt(velocity.x * velocity.x + velocity.y * velocity.y)
    stridePhase = (stridePhase + speed * deltaTime * 0.065) % (2 * math.pi)
    local pitch = math.sin(stridePhase) * 32 * math.min(speed / 150, 1)
    for _, limb in ipairs(voxelLimbs) do
        if limb.joint then
            limb.joint.Rotation = FRotator(pitch * limb.swing, 0, 0)
        end
    end
end

function Tick(deltaTime)
    if voxelLimbs then
        updateVoxelStride(deltaTime)
    end

    local portal = portals[obj.Name]
    if requested or not portal then
        return
    end

    local position = obj.Location
    local inside = math.abs(position.x - portal.x) <= 75
        and math.abs(position.y - portal.y) <= 100
        and position.z >= portal.floor - 30 and position.z <= portal.floor + 340
    if not inside then
        charge = 0.0
        return
    end

    charge = charge + deltaTime
    if charge >= chargeDuration then
        requested = true
        OpenLevel(portal.destination)
    end
end
