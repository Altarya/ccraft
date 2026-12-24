
local M = {}

local SKYLANDS_CLOUD_SUPPORT_DEPTH = 4
local SKYLANDS_CLOUD_SUPPORT_THRESHOLD = -0.15
local SKYLANDS_CLOUD_SUPPORT_DEPTH_STEP = 0.10
local SKYLANDS_CLOUD_DETACHED_THRESHOLD = 0.55

local function smoothMax(a, b, blendDistance)
    local h = math.max(
        blendDistance - math.abs(a - b),
        0.0
    ) / blendDistance

    return math.max(a, b) +
        h * h * blendDistance * 0.25
end

local function getSkylandsIndex(
    x, y, z,
    width,
    noiseHeight
)
    return (z * noiseHeight + y) * width + x
end

local function getSkylandsDensity(
    density,
    x, y, z,
    width,
    noiseHeight
)
    if y < 0 or y >= noiseHeight then
        return -1.0
    end

    return density[getSkylandsIndex(
        x, y, z,
        width,
        noiseHeight
    )]
end

local function getSkylandsMaterial(
    density,
    x, y, z,
    width,
    noiseHeight,
    ids,
    threshold
)
    local currentDensity = getSkylandsDensity(
        density,
        x, y, z,
        width,
        noiseHeight
    )

    if currentDensity < threshold then
        return ids.air
    end

    if getSkylandsDensity(
        density, x, y + 1, z,
        width, noiseHeight
    ) < threshold then
        return ids.grass
    end

    for depth = 2, 4 do
        if getSkylandsDensity(
            density, x, y + depth, z,
            width, noiseHeight
        ) < threshold then
            return ids.dirt
        end
    end

    return ids.stone
end

local function shouldPlaceCloud(
    density,
    clouds,
    continental,
    detail,
    x, y, z,
    width,
    noiseHeight,
    worldY,
    minY,
    maxY,
    centerY,
    halfHeight
)
    if worldY < minY or worldY > maxY then
        return false
    end

    local index = getSkylandsIndex(
        x, y, z,
        width,
        noiseHeight
    )

    if density[index] >= 0.35 then
        return false
    end

    local cloudNoise = clouds[index]

    -- Supported clouds.
    for depth = 1, SKYLANDS_CLOUD_SUPPORT_DEPTH do
        local above = getSkylandsDensity(
            density, x, y + depth, z,
            width, noiseHeight
        )

        if above >= 0.35 then
            local threshold =
                SKYLANDS_CLOUD_SUPPORT_THRESHOLD +
                (depth - 1) *
                SKYLANDS_CLOUD_SUPPORT_DEPTH_STEP

            return cloudNoise > threshold
        end
    end

    -- Detached formations.
    local verticalDistance =
        math.abs(worldY - centerY) / halfHeight

    local cloudDensity =
        cloudNoise * 0.70 +
        continental[index] * 0.20 +
        detail[index] * 0.10 -
        verticalDistance * 0.12

    return cloudDensity > SKYLANDS_CLOUD_DETACHED_THRESHOLD
end

function M.compose(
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
    local noiseHeight = 48

    -- Main terrain/cloud density composition.
    for z = 0, height - 1 do
        local worldZIndex = z

        for y = 0, height - 1 do
            local worldY = originY + y
            local skyY = worldY - skyBaseY + 8

            for x = 0, width - 1 do
                local index = (z * height + y) * width + x

                local cloudIndex = z * width + x
                local top = tonumber(cloudTop[cloudIndex])
                local bottom = tonumber(cloudBottom[cloudIndex])

                local cloudCoreDensity = math.min(
                    worldY - bottom + 0.5,
                    top - worldY + 0.5
                )

                local skyIndex = getSkylandsIndex(
                    x, skyY, z,
                    width,
                    noiseHeight
                )

                local cloudBridgeDensity = -1000000.0

                if worldY > top then
                    cloudBridgeDensity =
                        clouds[skyIndex] * bridgeHeight -
                        (worldY - top)
                end

                local cloudDensity = smoothMax(
                    cloudCoreDensity,
                    cloudBridgeDensity,
                    blendDistance
                )

                local skylandsRawDensity = density[skyIndex]

                local skylandsFieldDensity =
                    (skylandsRawDensity - densityThreshold) *
                    densityScale

                local combinedDensity = smoothMax(
                    cloudDensity,
                    skylandsFieldDensity,
                    blendDistance
                )

                if combinedDensity >= 0.0 then
                    if skylandsFieldDensity > 0.0 then
                        output[index] = getSkylandsMaterial(
                            density,
                            x,
                            skyY,
                            z,
                            width,
                            noiseHeight,
                            ids,
                            densityThreshold
                        )
                    elseif
                        cloudCoreDensity > cloudBridgeDensity and
                        cloudCoreDensity > 0.0
                    then
                        output[index] = ids.thickCloud
                    else
                        output[index] = ids.cloud
                    end
                end
            end
        end
    end

    -- Additional skylands cloud formations.
    for z = 0, height - 1 do
        for y = 0, height - 1 do
            local worldY = originY + y

            if worldY >= minY and worldY <= maxY then
                local skyY = worldY - skyBaseY + 8

                for x = 0, width - 1 do
                    local index = (z * height + y) * width + x

                    if output[index] == ids.air then
                        if shouldPlaceCloud(
                            density,
                            clouds,
                            continental,
                            detail,
                            x,
                            skyY,
                            z,
                            width,
                            noiseHeight,
                            worldY,
                            minY,
                            maxY,
                            centerY,
                            halfHeight
                        ) then
                            output[index] = ids.cloud
                        end
                    end
                end
            end
        end
    end
end

return M
