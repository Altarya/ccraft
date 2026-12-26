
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

-- These buffers belong to this worker's Lua state.
-- They are resized only if the grid dimensions change.
local classifyGrid = 0
local visited = nil
local queue = nil

local columnCount = 0
local firstY = nil
local dynamicColumns = nil
local surfaceAtSea = nil

local function ensureClassifyBuffers(grid)
    local count = grid * grid

    if classifyGrid == grid then
        return
    end

    classifyGrid = grid
    visited = ffi.new("uint8_t[?]", count)
    queue = ffi.new("int32_t[?]", count)
end

local function ensureColumnBuffers(count)
    if columnCount >= count then
        return
    end

    columnCount = count
    firstY = ffi.new("uint8_t[?]", count)
    dynamicColumns = ffi.new("uint8_t[?]", count)
    surfaceAtSea = ffi.new("uint8_t[?]", count)
end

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

    ensureClassifyBuffers(grid)

    local plane = grid * grid

    ffi.fill(visited, plane, 0)
    ffi.fill(dynamic, plane, 0)

    for start = 0, plane - 1 do
        if visited[start] == 0 then
            if heights[start] > seaLevel then
                visited[start] = 1
            else
                local head = 0
                local tail = 1
                local touchesBoundary = false

                queue[0] = start
                visited[start] = 1

                while head < tail do
                    local index = queue[head]
                    head = head + 1

                    local z = math.floor(index / grid)
                    local x = index - z * grid

                    if x == 0 or x == grid - 1 or
                       z == 0 or z == grid - 1 then
                        touchesBoundary = true
                    end

                    -- Left
                    if x > 0 then
                        local neighbor = index - 1

                        if visited[neighbor] == 0 then
                            visited[neighbor] = 1

                            if heights[neighbor] <= seaLevel then
                                queue[tail] = neighbor
                                tail = tail + 1
                            end
                        end
                    end

                    -- Right
                    if x < grid - 1 then
                        local neighbor = index + 1

                        if visited[neighbor] == 0 then
                            visited[neighbor] = 1

                            if heights[neighbor] <= seaLevel then
                                queue[tail] = neighbor
                                tail = tail + 1
                            end
                        end
                    end

                    -- Back
                    if z > 0 then
                        local neighbor = index - grid

                        if visited[neighbor] == 0 then
                            visited[neighbor] = 1

                            if heights[neighbor] <= seaLevel then
                                queue[tail] = neighbor
                                tail = tail + 1
                            end
                        end
                    end

                    -- Front
                    if z < grid - 1 then
                        local neighbor = index + grid

                        if visited[neighbor] == 0 then
                            visited[neighbor] = 1

                            if heights[neighbor] <= seaLevel then
                                queue[tail] = neighbor
                                tail = tail + 1
                            end
                        end
                    end
                end

                if not touchesBoundary and
                   tail <= maxDynamicColumns then
                    for i = 0, tail - 1 do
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

    local interiorWidth = width - pad * 2
    local interiorHeight = height - pad * 2

    local maxY = math.min(
        interiorHeight - 1,
        seaLevel - baseWorldY
    )

    if maxY < 0 then
        return false
    end

    local plane = width * height
    local columns = interiorWidth * interiorWidth

    ensureColumnBuffers(columns)

    -- Cache the fill start and column flags.
    -- Only interior columns are processed.
    for z = 0, interiorWidth - 1 do
        local heightRow = (z + pad) * width
        local columnRow = z * interiorWidth

        for x = 0, interiorWidth - 1 do
            local column = columnRow + x
            local heightIndex = heightRow + x + pad

            local surfaceHeight = heights[heightIndex]
            local localSurfaceY = surfaceHeight - baseWorldY

            if localSurfaceY <= 0 then
                firstY[column] = 0
            elseif localSurfaceY > maxY then
                firstY[column] = 255
            else
                firstY[column] = localSurfaceY
            end

            dynamicColumns[column] = dynamic[heightIndex]

            surfaceAtSea[column] =
                surfaceHeight == seaLevel and 1 or 0
        end
    end

    local hasFluids = false

    -- Iterate columns first. Dry columns cost only one check;
    -- wet columns visit only their potentially fillable layers.
    for z = 0, interiorWidth - 1 do
        local columnRow = z * interiorWidth
        local outputSlice = (z + pad) * plane

        for x = 0, interiorWidth - 1 do
            local column = columnRow + x
            local startY = firstY[column]

            if startY <= maxY then
                local outputColumn = outputSlice + x + pad
                local isDynamic = dynamicColumns[column] ~= 0
                local isSeaSurface = surfaceAtSea[column] ~= 0

                for y = startY, maxY do
                    local index =
                        outputColumn +
                        (y + pad) * width

                    local capacity = capacities[index]

                    if capacity > 0 then
                        local source =
                            baseWorldY + y == seaLevel

                        local excludedSlab =
                            source and
                            isSeaSurface and
                            y == startY and
                            slabMask[index] ~= 0

                        if not excludedSlab then
                            local amount = capacity

                            if source then
                                amount = math.floor(capacity / 2)
                            end

                            if amount > 0 then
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

    return hasFluids
end

return M
