
local ffi = require("ffi")

local skylands = dofile(
    "./resources/scripts/terrain/skylands.lua"
)

local M = {}

function M.generate(
    outputPtr,
    cloudTopPtr,
    cloudBottomPtr,
    densityPtr,
    cloudsPtr,
    continentalPtr,
    detailPtr,
    width,
    height,
    pad,
    originX,
    originY,
    originZ,
    skyBaseY,
    minY,
    maxY,
    centerY,
    halfHeight,
    bridgeHeight,
    blendDistance,
    densityScale,
    densityThreshold,
    skylandsActive
)
    local output = ffi.cast("uint8_t*", outputPtr)
    local cloudTop = ffi.cast("int64_t*", cloudTopPtr)
    local cloudBottom = ffi.cast("int64_t*", cloudBottomPtr)

    local blocks = terrainRegistry.blocks

    local ids = {
        air = assert(blocks["ccraft:air"]),
        grass = assert(blocks["ccraft:grass"]),
        dirt = assert(blocks["ccraft:dirt"]),
        stone = assert(blocks["ccraft:stone"]),
        cloud = assert(blocks["ccraft:cloud"]),
        thickCloud = assert(blocks["ccraft:thick_cloud"])
    }

    if skylandsActive then
        local density = ffi.cast("const float*", densityPtr)
        local clouds = ffi.cast("const float*", cloudsPtr)
        local continental = ffi.cast("const float*", continentalPtr)
        local detail = ffi.cast("const float*", detailPtr)

        skylands.compose(
            output,
            cloudTop,
            cloudBottom,
            density,
            clouds,
            continental,
            detail,
            width,
            height,
            originY,
            skyBaseY,
            minY,
            maxY,
            centerY,
            halfHeight,
            bridgeHeight,
            blendDistance,
            densityScale,
            densityThreshold,
            ids
        )
    else
        for z = 0, height - 1 do
            for y = 0, height - 1 do
                local worldY = originY + y
                local row = (z * height + y) * width
                local heightRow = z * width

                for x = 0, width - 1 do
                    local heightIndex = heightRow + x
                    local index = row + x

                    if
                        worldY >= cloudBottom[heightIndex] and
                        worldY <= cloudTop[heightIndex]
                    then
                        output[index] = ids.thickCloud
                    end
                end
            end
        end
    end

    -- Return whether the actual corner contains any blocks.
    for z = 1, height - 2 do
        for y = 1, height - 2 do
            local row = (z * height + y) * width

            for x = 1, width - 2 do
                if output[row + x] ~= ids.air then
                    return true
                end
            end
        end
    end

    return false
end

return M
