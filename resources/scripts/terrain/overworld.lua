local ffi = require("ffi")

local function clamp01(value)
    if value < 0.0 then return 0.0 end
    if value > 1.0 then return 1.0 end
    return value
end

local function smoothstep(edge0, edge1, value)
    local t = clamp01((value - edge0) / (edge1 - edge0))
    return t * t * (3.0 - 2.0 * t)
end

local M = {}

function M.generateHeightmap(
    continentalPtr,
    hillsPtr,
    mountainsPtr,
    detailPtr,
    lakesPtr,
    cloudContinentalPtr,
    cloudFormationsPtr,
    cloudDetailPtr,
    heightsPtr,
    cloudTopPtr,
    cloudBottomPtr,
    width,
    originXPtr,
    originZPtr,
    cloudBaseHeight
)
    local continental = ffi.cast("const float*", continentalPtr)
    local hills = ffi.cast("const float*", hillsPtr)
    local mountainsNoise = ffi.cast("const float*", mountainsPtr)
    local detail = ffi.cast("const float*", detailPtr)
    local lakes = ffi.cast("const float*", lakesPtr)

    local cloudContinental = ffi.cast("const float*", cloudContinentalPtr)
    local cloudFormations = ffi.cast("const float*", cloudFormationsPtr)
    local cloudDetail = ffi.cast("const float*", cloudDetailPtr)

    local heights = ffi.cast("int64_t*", heightsPtr)
    local cloudTop = ffi.cast("int64_t*", cloudTopPtr)
    local cloudBottom = ffi.cast("int64_t*", cloudBottomPtr)

    local count = width * width

    for index = 0, count - 1 do
        local continentalValue = continental[index]
        local hillsValue = hills[index]
        local mountainValue = mountainsNoise[index]
        local detailValue = detail[index]
        local lakeValue = lakes[index]

        local mountainMask = 1.0 - math.abs(mountainValue)

        local landMask = smoothstep(
            -0.15,
            0.35,
            continentalValue
        )

        local height =
            -1.0 +
            continentalValue * 12.0 +
            hillsValue * 5.0 +
            mountainMask * landMask * 24.0 +
            detailValue * 2.0

        if landMask > 0.45 and lakeValue > 0.35 then
            local lakeMask = smoothstep(
                0.35,
                0.7,
                lakeValue
            )

            height = height - lakeMask * 18.0
        end

        heights[index] = math.floor(height)

        local cloudContinentalValue = cloudContinental[index]
        local formationsValue = cloudFormations[index]
        local cloudDetailValue = cloudDetail[index]

        local topHeight =
            cloudBaseHeight +
            cloudContinentalValue * 220.0 +
            formationsValue * 110.0 +
            cloudDetailValue * 24.0

        local thicknessFactor = clamp01(
            0.5 + formationsValue * 0.25
        )

        local thickness =
            192.0 +
            thicknessFactor * 92.0

        local top = math.floor(topHeight)

        cloudTop[index] = top
        cloudBottom[index] = top - math.floor(thickness)
    end
end

function M.generateBlocks(
    heightsPtr,
    tunnelMaskPtr,
    cavernMaskPtr,
    outputPtr,
    width,
    height,
    originY,
    seaLevel,
    dirtDepth,
    beachDepth,
    caveMinY,
    caveHeight,
    hasCaveMasks
)
    local ffi = require("ffi")

    local heights = ffi.cast("const int64_t*", heightsPtr)
    local output = ffi.cast("unsigned char*", outputPtr)

    local tunnelMask = nil
    local cavernMask = nil

    if hasCaveMasks then
        tunnelMask = ffi.cast("const unsigned char*", tunnelMaskPtr)
        cavernMask = ffi.cast("const unsigned char*", cavernMaskPtr)
    end

    local blocks = terrainRegistry.blocks

    local AIR = assert(blocks["ccraft:air"])
    local GRASS = assert(blocks["ccraft:grass"])
    local DIRT = assert(blocks["ccraft:dirt"])
    local STONE = assert(blocks["ccraft:stone"])
    local SAND = assert(blocks["ccraft:sand"])

    local plane = width * width
    local volume = plane * height

    for z = 0, width - 1 do
        for y = 0, height - 1 do
            local worldY = originY + y

            for x = 0, width - 1 do
                local column = z * width + x
                local index = (z * height + y) * width + x

                local terrainHeight = heights[column]
                local blockType = AIR

                if worldY <= terrainHeight then
                    local beach =
                        terrainHeight <= seaLevel + beachDepth

                    if worldY == terrainHeight then
                        blockType = beach and SAND or GRASS
                    elseif beach and
                           worldY >= terrainHeight - beachDepth then
                        blockType = SAND
                    elseif worldY >= terrainHeight - dirtDepth then
                        blockType = DIRT
                    else
                        blockType = STONE
                    end

                    local depth = terrainHeight - worldY

                    local isTopSoil =
                        blockType == DIRT or blockType == GRASS

                    if hasCaveMasks and
                       (blockType == STONE or isTopSoil) and
                       depth >= -128 and
                       worldY >= caveMinY and
                       worldY < caveMinY + caveHeight then

                        local caveIndex =
                            (z * caveHeight + (worldY - caveMinY))
                            * width + x

                        if tunnelMask[caveIndex] ~= 0 or
                           (not isTopSoil and
                            cavernMask[caveIndex] ~= 0) then
                            blockType = AIR
                        end
                    end
                end

                output[index] = blockType
            end
        end
    end

    return volume
end

return M