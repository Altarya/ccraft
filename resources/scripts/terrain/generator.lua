local ffi = require("ffi")

ffi.cdef[[
    typedef long int64_t;
]]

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