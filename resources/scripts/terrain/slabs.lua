
local ffi = require("ffi")

local M = {}

-- Block IDs are uint8_t, so a 256-entry lookup is sufficient.
-- Build this once instead of looking up a Lua table for every voxel.
local canBeSlab = ffi.new("unsigned char[256]")

for id, enabled in pairs(terrainRegistry.canBeSlab) do
    if enabled then
        canBeSlab[id] = 1
    end
end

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
                local current = rowBase + x

                -- Reject non-candidates before checking neighbours.
                if canBeSlab[blockTypes[current]] ~= 0 then
                    if collision[current] ~= 0 then
                        local above = collision[current + width] ~= 0
                        local below = collision[current - width] ~= 0

                        if not (above and below) then
                            local covered = 0

                            if above then covered = covered + 1 end
                            if below then covered = covered + 1 end

                            if covered < 4 then
                                if collision[current - 1] ~= 0 then
                                    covered = covered + 1
                                end

                                if covered < 4 and
                                   collision[current + 1] ~= 0 then
                                    covered = covered + 1
                                end

                                if covered < 4 and
                                   collision[current - plane] ~= 0 then
                                    covered = covered + 1
                                end

                                if covered < 4 and
                                   collision[current + plane] ~= 0 then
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
end

return M
