
local ffi = require("ffi")

ffi.cdef[[
    typedef struct {
        uint16_t amount;
        uint16_t evaporationTicks;
        uint8_t type;
        uint8_t flags;
        uint8_t flowTicks;
    } TerrainFluidCell;
]]

local M = {}

local SOURCE_FLAG = 1
local STATIC_FLAG = 2

-- --------------------------------------------------
-- Water-column classification
-- --------------------------------------------------

function M.classifyWaterColumns(
    heightsPtr,
    dynamicPtr,
    grid,
    maxDynamicColumns,
    seaLevel
)
    local heights = ffi.cast("const int64_t*", heightsPtr)
    local dynamic = ffi.cast("uint8_t*", dynamicPtr)

    local plane = grid * grid

    local visited = {}
    local queue = {}

    for i = 0, plane - 1 do
        dynamic[i] = 0
        visited[i + 1] = false
    end

    local directions = {
        {-1,  0},
        { 1,  0},
        { 0, -1},
        { 0,  1}
    }

    for start = 0, plane - 1 do
        if visited[start + 1] then
            goto continue
        end

        if tonumber(heights[start]) > seaLevel then
            visited[start + 1] = true
            goto continue
        end

        local head = 1
        local tail = 1

        local touchesBoundary = false

        queue[1] = start
        visited[start + 1] = true

        while head <= tail do
            local index = queue[head]
            head = head + 1

            local x = index % grid
            local z = math.floor(index / grid)

            if
                x == 0 or x == grid - 1 or
                z == 0 or z == grid - 1
            then
                touchesBoundary = true
            end

            for d = 1, 4 do
                local nx = x + directions[d][1]
                local nz = z + directions[d][2]

                if
                    nx >= 0 and nx < grid and
                    nz >= 0 and nz < grid
                then
                    local neighbor = nz * grid + nx
                    local visitedIndex = neighbor + 1

                    if not visited[visitedIndex] then
                        visited[visitedIndex] = true

                        if tonumber(heights[neighbor]) <= seaLevel then
                            tail = tail + 1
                            queue[tail] = neighbor
                        end
                    end
                end
            end
        end

        if not touchesBoundary and tail <= maxDynamicColumns then
            for i = 1, tail do
                dynamic[queue[i]] = 1
            end
        end

        ::continue::
    end
end

-- --------------------------------------------------
-- Fluid placement
-- --------------------------------------------------

function M.generate(
    outputPtr,
    heightsPtr,
    dynamicPtr,
    capacitiesPtr,
    slabMaskPtr,
    width,
    height,
    pad,
    baseWorldY,
    seaLevel
)
    local output = ffi.cast("TerrainFluidCell*", outputPtr)
    local heights = ffi.cast("const int64_t*", heightsPtr)
    local dynamic = ffi.cast("const uint8_t*", dynamicPtr)
    local capacities = ffi.cast("const uint16_t*", capacitiesPtr)
    local slabMask = ffi.cast("const uint8_t*", slabMaskPtr)

    local fluids = terrainRegistry.fluids

    local waterId = assert(
        fluids["ccraft:water"],
        "Missing fluid definition: ccraft:water"
    )

    local hasFluids = false

    for z = 0, height - 1 do
        for y = 0, height - 1 do
            local worldY = baseWorldY + y

            if worldY <= seaLevel then
                for x = 0, width - 1 do
                    local heightIndex =
                        (z + pad) * width + (x + pad)

                    local heightValue = tonumber(heights[heightIndex])

                    -- Do not fill terrain below its surface.
                    if worldY >= heightValue then
                        local index =
                            ((z + pad) * height + (y + pad)) * width +
                            (x + pad)

                        -- Preserve the original sea-level slab exception.
                        if not (
                            slabMask[index] ~= 0 and
                            worldY == heightValue and
                            heightValue == seaLevel
                        ) then
                            local capacity = capacities[index]

                            if capacity > 0 then
                                local source = worldY == seaLevel
                                local amount = source
                                    and math.floor(capacity / 2)
                                    or capacity

                                if amount > 0 then
                                    local isDynamic =
                                        dynamic[heightIndex] ~= 0

                                    local flags = 0

                                    if source then
                                        flags = flags + SOURCE_FLAG
                                    end

                                    if not isDynamic then
                                        flags = flags + STATIC_FLAG
                                    end

                                    output[index].amount = amount
                                    output[index].evaporationTicks = 0
                                    output[index].type = waterId
                                    output[index].flags = flags
                                    output[index].flowTicks = 0

                                    hasFluids = true
                                end
                            end
                        end
                    end
                end
            end
        end
    end

    return hasFluids
end

return M
