
local ffi = require("ffi")

local M = {}

-- Explicit terrain-generation policy.
-- This list is intentionally independent of block TOML properties.
local slabBlockNames = {
    "ccraft:grass",
    "ccraft:dirt",
    "ccraft:stone",
    "ccraft:sand",
    "ccraft:glass",
    "ccraft:marble",
    "ccraft:planks",
    "ccraft:crystal",
    "ccraft:bedrock"
}

-- Runtime-ID lookup tables, built once per worker.
local canBecomeSlab = ffi.new("uint8_t[256]")
local isCollidable = ffi.new("uint8_t[256]")

for id, collidable in pairs(terrainRegistry.collidable) do
    if collidable then
        isCollidable[id] = 1
    end
end

for _, name in ipairs(slabBlockNames) do
    local id = assert(
        terrainRegistry.blocks[name],
        "Slab list references an undefined block: " .. name
    )

    canBecomeSlab[id] = 1
end

function M.generate(
    blockTypesPtr,
    slabOutputPtr,
    flipOutputPtr,
    width,
    height,
    depth,
    pad
)
    local blockTypes =
        ffi.cast("const uint8_t*", blockTypesPtr)

    local slabOutput =
        ffi.cast("uint8_t*", slabOutputPtr)

    local flipOutput =
        ffi.cast("uint8_t*", flipOutputPtr)

    local plane = width * height
    local volume = plane * depth

    ffi.fill(slabOutput, volume, 0)
    ffi.fill(flipOutput, volume, 0)

    local firstX = pad
    local lastX = width - pad - 1
    local firstY = pad
    local lastY = height - pad - 1
    local firstZ = pad
    local lastZ = depth - pad - 1

    for z = firstZ, lastZ do
        local sliceBase = z * plane

        for y = firstY, lastY do
            local rowBase = sliceBase + y * width

            for x = firstX, lastX do
                local index = rowBase + x
                local blockId = blockTypes[index]

                if canBecomeSlab[blockId] ~= 0 and
                   isCollidable[blockId] ~= 0 then

                    local above =
                        isCollidable[blockTypes[index + width]] ~= 0

                    local below =
                        isCollidable[blockTypes[index - width]] ~= 0

                    if not (above and below) then
                        local covered = 0

                        if above then covered = covered + 1 end
                        if below then covered = covered + 1 end

                        if covered < 4 then
                            if isCollidable[blockTypes[index - 1]] ~= 0 then
                                covered = covered + 1
                            end

                            if covered < 4 and
                               isCollidable[blockTypes[index + 1]] ~= 0 then
                                covered = covered + 1
                            end

                            if covered < 4 and
                               isCollidable[blockTypes[index - plane]] ~= 0 then
                                covered = covered + 1
                            end

                            if covered < 4 and
                               isCollidable[blockTypes[index + plane]] ~= 0 then
                                covered = covered + 1
                            end
                        end

                        if covered < 4 then
                            slabOutput[index] = 1

                            if above then
                                flipOutput[index] = 1
                            end
                        end
                    end
                end
            end
        end
    end
end

return M
