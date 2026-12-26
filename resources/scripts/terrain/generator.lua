
local ffi = require("ffi")

ffi.cdef[[
    typedef long int64_t;
]]

-- --------------------------------------------------
-- Definition registry
-- --------------------------------------------------

local function buildRegistry(input)
    assert(input, "Definition data was not supplied by C")
    assert(type(input.blocks) == "table")
    assert(type(input.fluids) == "table")

    local registry = {
        blocks = {},
        fluids = {},

        blockDefinitions = {},
        blockDefinitionsById = {},

        fluidDefinitions = {},
        fluidDefinitionsById = {},

        collidable = {}
    }

    for _, definition in ipairs(input.blocks) do
        assert(type(definition.name) == "string",
            "Block definition has no valid name")

        assert(type(definition.id) == "number",
            "Block definition has no valid ID")

        assert(registry.blocks[definition.name] == nil,
            "Duplicate block definition: " .. definition.name)

        local properties = assert(
            definition.properties,
            "Block definition has no properties table: "
                .. definition.name
        )

        registry.blocks[definition.name] = definition.id

        registry.blockDefinitions[definition.name] = definition
        registry.blockDefinitionsById[definition.id] = definition

        registry.collidable[definition.id] =
            properties.collidable == true
    end

    for _, definition in ipairs(input.fluids) do
        assert(type(definition.name) == "string",
            "Fluid definition has no valid name")

        assert(type(definition.id) == "number",
            "Fluid definition has no valid ID")

        assert(registry.fluids[definition.name] == nil,
            "Duplicate fluid definition: " .. definition.name)

        registry.fluids[definition.name] = definition.id

        registry.fluidDefinitions[definition.name] = definition
        registry.fluidDefinitionsById[definition.id] = definition
    end

    assert(registry.blocks["ccraft:air"] == 0,
        "The block registry must reserve ID 0 for air")

    return registry
end

local registry = buildRegistry(terrainDefinitionInput)

terrainDefinitionInput = nil
terrainRegistry = registry

-- --------------------------------------------------
-- Generation modules
-- --------------------------------------------------

local function loadModule(name)
    return dofile("./resources/scripts/terrain/" .. name .. ".lua")
end

local overworld = loadModule("overworld")
local caves = loadModule("caves")
local cloudCover = loadModule("cloud_cover")
local vegetation = loadModule("vegetation")
local fluids = loadModule("fluids")
local slabs = loadModule("slabs")

-- --------------------------------------------------
-- C-facing entry points
-- --------------------------------------------------

function terrainGenerateHeightmap(...)
    return overworld.generateHeightmap(...)
end

function terrainGenerateCaveMasks(...)
    return caves.generateMasks(...)
end

function terrainGenerateOverworldBlocks(...)
    return overworld.generateBlocks(...)
end

function terrainGenerateCloudCover(...)
    return cloudCover.generate(...)
end

-- Vegetation and slab selection share one C/Lua boundary.
-- Slabs run after vegetation so they see the final block IDs.
function terrainGenerateVegetation(
    outputPtr,
    heightsPtr,
    skylandsScratch,
    skylandsLakes,
    width,
    height,
    pad,
    baseWorldX,
    baseWorldY,
    baseWorldZ,
    worldBaseY,
    skylandsMinY,
    skylandsMaxY,
    skylandsDensityThreshold,
    seaLevel,
    beachDepth,
    seedHigh,
    seedLow,
    skylandsActive,
    slabOutputPtr,
    flipOutputPtr
)
    vegetation.generate(
        outputPtr,
        heightsPtr,
        skylandsScratch,
        skylandsLakes,
        width,
        height,
        pad,
        baseWorldX,
        baseWorldY,
        baseWorldZ,
        worldBaseY,
        skylandsMinY,
        skylandsMaxY,
        skylandsDensityThreshold,
        seaLevel,
        beachDepth,
        seedHigh,
        seedLow,
        skylandsActive
    )

    slabs.generate(
        outputPtr,
        slabOutputPtr,
        flipOutputPtr,
        width,
        height,
        width,
        pad
    )
end

function terrainClassifyWaterColumns(...)
    return fluids.classifyWaterColumns(...)
end

function terrainGenerateFluids(...)
    return fluids.generate(...)
end
