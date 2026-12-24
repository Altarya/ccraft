local ffi = require("ffi")

local M = {}

function M.generateMasks(
    tunnelAPtr,
    tunnelBPtr,
    cavernPtr,
    detailPtr,
    tunnelMaskPtr,
    cavernMaskPtr,
    width,
    height
)
    local tunnelA = ffi.cast("const float*", tunnelAPtr)
    local tunnelB = ffi.cast("const float*", tunnelBPtr)
    local cavern = ffi.cast("const float*", cavernPtr)
    local detail = ffi.cast("const float*", detailPtr)

    local tunnelMask = ffi.cast("unsigned char*", tunnelMaskPtr)
    local cavernMask = ffi.cast("unsigned char*", cavernMaskPtr)

    local count = width * height * width

    local tunnelThreshold = 0.06
    local cavernThreshold = 0.26
    local detailThreshold = 0.11

    for index = 0, count - 1 do
        local a = tunnelA[index]
        local b = tunnelB[index]

        tunnelMask[index] =
            (math.abs(a) < tunnelThreshold and
             math.abs(b) < tunnelThreshold) and 1 or 0

        local threshold =
            cavernThreshold + detail[index] * detailThreshold

        cavernMask[index] =
            cavern[index] > threshold and 1 or 0
    end
end

return M