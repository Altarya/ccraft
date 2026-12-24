
local ffi = require("ffi")
local bit = require("bit")

local M = {}

local u32 = 4294967296
local limb = 65536

-- --------------------------------------------------
-- 64-bit integer helpers
-- --------------------------------------------------

local function xor64(a, b)
    return {
        bit.bxor(a[1], b[1]),
        bit.bxor(a[2], b[2])
    }
end

local function add64(a, b)
    local lo = a[2] + b[2]
    local carry = 0

    if lo >= u32 then
        lo = lo - u32
        carry = 1
    end

    return {
        (a[1] + b[1] + carry) % u32,
        lo
    }
end

local function shiftRight64(a, n)
    if n == 0 then return {a[1], a[2]} end

    if n < 32 then
        return {
            bit.rshift(a[1], n),
            bit.bor(
                bit.rshift(a[2], n),
                bit.lshift(a[1], 32 - n)
            )
        }
    end

    return {
        0,
        bit.rshift(a[1], n - 32)
    }
end

local function multiply64(a, b)
    local aa = {
        a[2] % limb,
        math.floor(a[2] / limb),
        a[1] % limb,
        math.floor(a[1] / limb)
    }

    local bb = {
        b[2] % limb,
        math.floor(b[2] / limb),
        b[1] % limb,
        math.floor(b[1] / limb)
    }

    local result = {}
    local carry = 0

    for i = 1, 4 do
        local value = carry

        for j = 1, i do
            value = value + aa[j] * bb[i - j + 1]
        end

        result[i] = value % limb
        carry = math.floor(value / limb)
    end

    return {
        result[4] * limb + result[3],
        result[2] * limb + result[1]
    }
end

local function mix64(value)
    value = xor64(value, shiftRight64(value, 30))
    value = multiply64(value, {
        0xBF58476D,
        0x1CE4E5B9
    })

    value = xor64(value, shiftRight64(value, 27))
    value = multiply64(value, {
        0x94D049BB,
        0x133111EB
    })

    return xor64(value, shiftRight64(value, 31))
end

local function signedCoordinate(value)
    value = tonumber(value)

    return {
        value < 0 and 0xFFFFFFFF or 0,
        value % u32
    }
end

local HASH_GOLDEN = {
    0x9E3779B9,
    0x7F4A7C15
}

local function coordinateHash(x, z, seed)
    local hx = mix64(signedCoordinate(x))
    local hz = mix64(add64(
        signedCoordinate(z),
        HASH_GOLDEN
    ))

    return mix64(xor64(
        xor64(seed, hx),
        hz
    ))
end

local function hashModulo(hash, divisor)
    -- The low 32 bits are sufficient for these small ranges.
    return hash[2] % divisor
end

local function hashShiftedModulo(hash, shift, divisor)
    return hashModulo(shiftRight64(hash, shift), divisor)
end

-- --------------------------------------------------
-- Grid helpers
-- --------------------------------------------------

local function positiveMod(value, divisor)
    local result = value % divisor
    if result < 0 then result = result + divisor end
    return result
end

local function blockIndex(x, y, z, width, height, pad)
    return (
        (z + pad) * height + (y + pad)
    ) * width + (x + pad)
end

local function heightIndex(x, z, width, pad)
    return (z + pad) * width + (x + pad)
end

local function skylandsIndex(x, y, z, width, noiseHeight)
    return (z * noiseHeight + y) * width + x
end

local function putIfAir(output, index, id, ids)
    if output[index] ~= ids.air then
        return false
    end

    output[index] = id
    return true
end

-- --------------------------------------------------
-- Skylands trees
-- --------------------------------------------------

local function generateSkylandsTrees(
    output,
    heights,
    density,
    lakes,
    width,
    height,
    pad,
    originX,
    originY,
    originZ,
    skyBaseY,
    minY,
    maxY,
    densityThreshold,
    seed,
    ids
)
    local noiseHeight = 48

    for z = 0, height - 1 do
        for x = 0, width - 1 do
            local worldX = originX + x
            local worldZ = originZ + z

            if
                positiveMod(worldX, 24) ~= 12 or
                positiveMod(worldZ, 24) ~= 12
            then
                goto continue
            end

            local hash = coordinateHash(worldX, worldZ, seed)

            if hashModulo(hash, 100) >= 42 then
                goto continue
            end

            local lakeNoise = lakes[z * width + x]

            if lakeNoise > 0.60 then
                goto continue
            end

            local surfaceY = -1

            for y = height - 2, 1, -1 do
                local worldY = originY + y

                if worldY >= minY and worldY <= maxY then
                    local index = blockIndex(
                        x, y, z, width, height, pad
                    )

                    if output[index] == ids.grass then
                        local skyY = worldY - skyBaseY + 8

                        local above = -1.0

                        if skyY + 1 >= 0 and skyY + 1 < noiseHeight then
                            above = density[skylandsIndex(
                                x, skyY + 1, z,
                                width, noiseHeight
                            )]
                        end

                        if above < densityThreshold then
                            surfaceY = y
                            break
                        end
                    end
                end
            end

            if surfaceY < 0 then
                goto continue
            end

            local treeHeight =
                5 + hashShiftedModulo(hash, 8, 4)

            local treeTopY = surfaceY + treeHeight

            if treeTopY + 2 >= height then
                goto continue
            end

            -- Trunk.
            for y = surfaceY + 1, treeTopY do
                local index = blockIndex(
                    x, y, z, width, height, pad
                )

                putIfAir(output, index, ids.wood, ids)
            end

            -- Rounded canopy.
            for dy = -2, 2 do
                local radius = math.abs(dy) == 2 and 1 or 2

                for dz = -radius, radius do
                    for dx = -radius, radius do
                        if dx * dx + dz * dz <= radius * radius + 1 then
                            local tx = x + dx
                            local ty = treeTopY + dy
                            local tz = z + dz

                            if
                                tx >= 0 and tx < width and
                                ty >= 0 and ty < height and
                                tz >= 0 and tz < width
                            then
                                local index = blockIndex(
                                    tx, ty, tz,
                                    width, height, pad
                                )

                                putIfAir(
                                    output, index, ids.leaves, ids
                                )
                            end
                        end
                    end
                end
            end

            ::continue::
        end
    end
end

-- --------------------------------------------------
-- Overworld dead trees
-- --------------------------------------------------

local branchDirections = {
    { 1,  0}, {-1,  0},
    { 0,  1}, { 0, -1},
    { 1,  1}, {-1,  1},
    { 1, -1}, {-1, -1}
}

local function generateDeadTrees(
    output,
    heights,
    width,
    height,
    pad,
    originX,
    originY,
    originZ,
    seaLevel,
    beachDepth,
    seed,
    ids
)
    for z = -pad, width - pad - 1 do
        for x = -pad, width - pad - 1 do
            local worldX = originX + x
            local worldZ = originZ + z

            if
                positiveMod(worldX, 24) ~= 12 or
                positiveMod(worldZ, 24) ~= 12
            then
                goto continue
            end

            local treeBase = tonumber(heights[
                heightIndex(x, z, width, pad)
            ])

            if treeBase <= seaLevel + beachDepth then
                goto continue
            end

            local hash = coordinateHash(worldX, worldZ, seed)

            if hashModulo(hash, 100) >= 18 then
                goto continue
            end

            local treeHeight =
                5 + hashShiftedModulo(hash, 8, 5)

            local localBaseY = treeBase - originY

            -- Main trunk.
            for ty = 1, treeHeight do
                local localY = localBaseY + ty

                if localY >= -pad and localY < height - pad then
                    local index = blockIndex(
                        x, localY, z, width, height, pad
                    )

                    putIfAir(output, index, ids.wood, ids)
                end
            end

            -- Branches.
            local branchCount =
                3 + hashShiftedModulo(hash, 16, 4)

            for branch = 0, branchCount - 1 do
                local branchHash = mix64(add64(
                    hash,
                    {0, branch}
                ))

                local direction =
                    hashModulo(branchHash, 8) + 1

                local dx = branchDirections[direction][1]
                local dz = branchDirections[direction][2]

                local branchLength =
                    2 + hashShiftedModulo(branchHash, 8, 3)

                local branchStart =
                    2 + hashShiftedModulo(
                        branchHash, 16, treeHeight - 2
                    )

                local upwardHalf =
                    hashShiftedModulo(branchHash, 32, 2) == 1

                for step = 1, branchLength do
                    local tx = x + dx * step
                    local tz = z + dz * step

                    local upward

                    if upwardHalf then
                        upward = math.floor(step / 2)
                    else
                        upward = math.floor(step / 3)
                    end

                    local ty = localBaseY + branchStart + upward

                    if
                        tx >= -pad and tx < width - pad and
                        ty >= -pad and ty < height - pad and
                        tz >= -pad and tz < width - pad
                    then
                        local index = blockIndex(
                            tx, ty, tz, width, height, pad
                        )

                        putIfAir(output, index, ids.wood, ids)
                    end
                end
            end

            ::continue::
        end
    end
end

-- --------------------------------------------------
-- Entry point
-- --------------------------------------------------

function M.generate(
    outputPtr,
    heightsPtr,
    densityPtr,
    lakesPtr,
    width,
    height,
    pad,
    originX,
    originY,
    originZ,
    skyBaseY,
    minY,
    maxY,
    densityThreshold,
    seaLevel,
    beachDepth,
    seedHigh,
    seedLow,
    skylandsActive
)
    local output = ffi.cast("uint8_t*", outputPtr)
    local heights = ffi.cast("const int64_t*", heightsPtr)

    local blocks = terrainRegistry.blocks

    local ids = {
        air = assert(blocks["ccraft:air"]),
        grass = assert(blocks["ccraft:grass"]),
        wood = assert(blocks["ccraft:wood"]),
        leaves = assert(blocks["ccraft:leaves"])
    }

    local seed = {seedHigh, seedLow}

    if skylandsActive then
        local density = ffi.cast("const float*", densityPtr)
        local lakes = ffi.cast("const float*", lakesPtr)

        generateSkylandsTrees(
            output,
            heights,
            density,
            lakes,
            width,
            height,
            pad,
            originX,
            originY,
            originZ,
            skyBaseY,
            minY,
            maxY,
            densityThreshold,
            seed,
            ids
        )
    end

    generateDeadTrees(
        output,
        heights,
        width,
        height,
        pad,
        originX,
        originY,
        originZ,
        seaLevel,
        beachDepth,
        seed,
        ids
    )
end

return M
