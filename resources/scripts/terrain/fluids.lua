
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

    for start = 0, plane - 1 do
        if not visited[start + 1] then
            if tonumber(heights[start]) > seaLevel then
                visited[start + 1] = true
            else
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

                    if x == 0 or x == grid - 1 or
                       z == 0 or z == grid - 1 then
                        touchesBoundary = true
                    end

                    -- Left
                    if x > 0 then
                        local neighbor = index - 1
                        local vi = neighbor + 1

                        if not visited[vi] then
                            visited[vi] = true

                            if heights[neighbor] <= seaLevel then
                                tail = tail + 1
                                queue[tail] = neighbor
                            end
                        end
                    end

                    -- Right
                    if x < grid - 1 then
                        local neighbor = index + 1
                        local vi = neighbor + 1

                        if not visited[vi] then
                            visited[vi] = true

                            if heights[neighbor] <= seaLevel then
                                tail = tail + 1
                                queue[tail] = neighbor
                            end
                        end
                    end

                    -- Back
                    if z > 0 then
                        local neighbor = index - grid
                        local vi = neighbor + 1

                        if not visited[vi] then
                            visited[vi] = true

                            if heights[neighbor] <= seaLevel then
                                tail = tail + 1
                                queue[tail] = neighbor
                            end
                        end
                    end

                    -- Front
                    if z < grid - 1 then
                        local neighbor = index + grid
                        local vi = neighbor + 1

                        if not visited[vi] then
                            visited[vi] = true

                            if heights[neighbor] <= seaLevel then
                                tail = tail + 1
                                queue[tail] = neighbor
                            end
                        end
                    end
                end

                if not touchesBoundary and tail <= maxDynamicColumns then
                    for i = 1, tail do
                        dynamic[queue[i]] = 1
                    end
                end
            end
        end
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

    local waterId = assert(
        terrainRegistry.fluids["ccraft:water"],
        "Missing fluid definition: ccraft:water"
    )

    local maxY = math.min(height - 1, seaLevel - baseWorldY)

    -- Entire corner is above sea level.
    if maxY < 0 then
        return false
    end

    local plane = width * height

    -- Cache the first potentially fillable vertical position
    -- for each horizontal column.
    local firstY = ffi.new("uint8_t[?]", width * width)
    local dynamicColumns = ffi.new("uint8_t[?]", width * width)
    local surfaceAtSea = ffi.new("uint8_t[?]", width * width)

    for z = 0, height - 1 do
        local heightRow = (z + pad) * width
        local columnRow = z * width

        for x = 0, width - 1 do
            local column = columnRow + x
            local heightIndex = heightRow + x + pad

            local surfaceHeight = tonumber(heights[heightIndex])
            local localSurfaceY = surfaceHeight - baseWorldY

            if localSurfaceY <= 0 then
                firstY[column] = 0
            elseif localSurfaceY > maxY then
                firstY[column] = maxY + 1
            else
                firstY[column] = localSurfaceY
            end

            dynamicColumns[column] = dynamic[heightIndex]
            surfaceAtSea[column] = surfaceHeight == seaLevel and 1 or 0
        end
    end

    local hasFluids = false

    -- Keep X as the innermost loop for contiguous output writes.
    for z = 0, height - 1 do
        local columnRow = z * width
        local outputSlice = (z + pad) * plane

        for y = 0, maxY do
            local worldY = baseWorldY + y
            local outputRow = outputSlice + (y + pad) * width + pad
            local source = worldY == seaLevel

            for x = 0, width - 1 do
                local column = columnRow + x

                if y >= firstY[column] then
                    local index = outputRow + x
                    local capacity = capacities[index]

                    if capacity > 0 then
                        -- Preserve the original sea-level slab exception.
                        if not (
                            source and
                            surfaceAtSea[column] ~= 0 and
                            y == firstY[column] and
                            slabMask[index] ~= 0
                        ) then
                            local amount = capacity

                            if source then
                                amount = math.floor(capacity / 2)
                            end

                            if amount > 0 then
                                local flags = 0

                                if source then
                                    flags = flags + SOURCE_FLAG
                                end

                                if dynamicColumns[column] == 0 then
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

    return hasFluids
end

return M
