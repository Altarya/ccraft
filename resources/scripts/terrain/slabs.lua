
local ffi = require("ffi")

local M = {}

function M.generate(
    blockTypesPtr,
    collisionPtr,
    slabOutputPtr,
    flipOutputPtr,
    width,
    height,
    depth,
    pad
)
    local blockTypes = ffi.cast("const unsigned char*", blockTypesPtr)
    local collision = ffi.cast("const unsigned char*", collisionPtr)

    local slabOutput = ffi.cast("unsigned char*", slabOutputPtr)
    local flipOutput = ffi.cast("unsigned char*", flipOutputPtr)

    local canBeSlab = terrainRegistry.canBeSlab

    local volume = width * height * depth

    ffi.fill(slabOutput, volume, 0)
    ffi.fill(flipOutput, volume, 0)

    -- Coordinates are already padded-array coordinates.
    local function index(x, y, z)
        return x + y * width + z * width * height
    end

    -- Only process the unpadded interior.
    for z = pad, depth - pad - 1 do
        for y = pad, height - pad - 1 do
            for x = pad, width - pad - 1 do
                local current = index(x, y, z)
                local blockId = blockTypes[current]

                if canBeSlab[blockId] and collision[current] ~= 0 then
                    local above = collision[index(x, y + 1, z)] ~= 0
                    local below = collision[index(x, y - 1, z)] ~= 0

                    if not (above and below) then
                        local covered = 0

                        if above then covered = covered + 1 end
                        if below then covered = covered + 1 end

                        if covered < 4 then
                            if collision[index(x - 1, y, z)] ~= 0 then
                                covered = covered + 1
                            end

                            if covered < 4 and
                               collision[index(x + 1, y, z)] ~= 0 then
                                covered = covered + 1
                            end

                            if covered < 4 and
                               collision[index(x, y, z - 1)] ~= 0 then
                                covered = covered + 1
                            end

                            if covered < 4 and
                               collision[index(x, y, z + 1)] ~= 0 then
                                covered = covered + 1
                            end
                        end

                        if covered < 4 then
                            slabOutput[current] = 1

                            if above then
                                flipOutput[current] = 1
                            end
                        end
                    end
                end
            end
        end
    end
end

return M
