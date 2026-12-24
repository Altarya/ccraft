local ffi = require("ffi")

ffi.cdef[[
    typedef long int64_t;
]]

local registry = terrainRegistry

assert(registry, "Terrain definition registry was not initialized")
assert(registry.blocks["ccraft:air"] == 0,
    "The terrain registry must reserve block ID 0 for air")

local overworld = dofile(
    "./resources/scripts/terrain/overworld.lua"
)

local caves = dofile(
    "./resources/scripts/terrain/caves.lua"
)

-- C-facing entry points.
-- Keep these names stable while the C bridge is migrated.

function terrainGenerateHeightmap(...)
    return overworld.generateHeightmap(...)
end

function terrainGenerateCaveMasks(...)
    return caves.generateMasks(...)
end

function terrainGenerateOverworldBlocks(...)
    return overworld.generateBlocks(...)
end