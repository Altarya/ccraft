local HUD = {}
_G.HUD = HUD

---@diagnostic disable-next-line: undefined-global
local document = Ccast("void*", hudDocument)
assert(document ~= nil and document ~= NULL_POINTER,
    "HUD document was not exposed to Lua")
local initialized = false

local theme = {
    color  = "#fab639",
    bright = "#ffe0a0",
    dim    = "#9b7131",
    dark   = "#10150f",
    danger = "#e45b45",
    warning = "#d58b39"
}

local chatMessages = {}
local chatLimit = 8

local selectedSlot = 1

local notificationSlots = {}
local notificationQueue = {}

local notificationLifetime = 4.0
local notificationExitDuration = 0.35

-- Distance between notification rows, including their gap.
-- Adjust this to match your notification card height + CSS gap.
local notificationShiftDistance = 64

local maxNotifications = 3

local compassWidth = 320
local compassPixelsPerDegree = 2.5
local minimapRadius = 85


-- INTERNAL HELPERS


local function requireDocument()
    if not initialized or document == nil or document == NULL_POINTER then
        error("HUD has not been initialized with a valid document")
    end
end

local function setProperty(id, property, value)
    requireDocument()

    C.setRmlDocElementProperty(
        document,
        id,
        property,
        tostring(value)
    )
end

local function setClass(id, className, enabled)
    requireDocument()

    C.rmlSetElementClass(
        document,
        id,
        className,
        enabled and 1 or 0
    )
end

local function setMarkup(id, markup)
    requireDocument()

    C.setRmlDocElementProperty(
        document,
        id,
        nil,
        markup
    )
end

local function setText(id, value)
    -- SetInnerRML parses markup, so escape player-provided text.
    value = tostring(value or "")

    value = value:gsub("&", "&amp;")
    value = value:gsub("<", "&lt;")
    value = value:gsub(">", "&gt;")
    value = value:gsub('"', "&quot;")
    value = value:gsub("'", "&apos;")

    setMarkup(id, value)
end

local function setVisible(id, visible)
    -- Use the property bridge here rather than the supplied
    -- SetClass-based display helper.
    setProperty(id, "display", visible and "flex" or "none")
end

local function clamp(value, minimum, maximum)
    return math.max(minimum, math.min(maximum, value))
end

local function percentage(value, maximum)
    if maximum <= 0 then
        return 0
    end

    return clamp((value / maximum) * 100, 0, 100)
end

local function formatNumber(value, decimals)
    return string.format("%." .. (decimals or 0) .. "f", value)
end

local function escapeAttribute(value)
    value = tostring(value or "")
    value = value:gsub("&", "&amp;")
    value = value:gsub('"', "&quot;")
    value = value:gsub("<", "&lt;")
    value = value:gsub(">", "&gt;")
    return value
end

local function normalizeHeading(degrees)
    return degrees % 360
end

local function makeSvgStart(viewBox, width, height)
    return string.format(
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="%s" width="%d" height="%d">',
        viewBox,
        width,
        height
    )
end


-- INITIALIZATION


function HUD.isInitialized()
    return initialized
end


-- THEME


function HUD.setTheme(color, bright, dim)
    theme.color = color or theme.color
    theme.bright = bright or theme.bright
    theme.dim = dim or theme.dim

    if not initialized then
        return
    end

    setProperty("hud", "--pip-color", theme.color)
    setProperty("hud", "--pip-bright", theme.bright)
    setProperty("hud", "--pip-dim", theme.dim)

    -- Regenerate SVGs which contain literal SVG colours.
    HUD.setCrosshairCombat(false)
end


-- PLAYER STATUS


local function setMeter(name, current, maximum)
    local value = percentage(current, maximum)

    setProperty(name .. "-fill", "width", formatNumber(value, 2) .. "%")
    setText(name .. "-value", formatNumber(current))
end

function HUD.setHealth(current, maximum)
    maximum = maximum or 100
    setMeter("health", current, maximum)

    if current <= maximum * 0.25 then
        setProperty("health-fill", "background-color", theme.danger)
    else
        setProperty("health-fill", "background-color", theme.color)
    end
end

function HUD.setStamina(current, maximum)
    maximum = maximum or 100
    setMeter("stamina", current, maximum)

    if current <= maximum * 0.25 then
        setProperty("stamina-fill", "background-color", theme.danger)
    else
        setProperty("stamina-fill", "background-color", theme.color)
    end
end

function HUD.setFatigue(current, maximum)
    maximum = maximum or 100
    setMeter("fatique", current, maximum)

    if current <= maximum * 0.25 then
        setProperty("fatique-fill", "background-color", theme.danger)
    else
        setProperty("fatique-fill", "background-color", theme.color)
    end
end

function HUD.setRadiation(current, maximum)
    maximum = maximum or 100
    setMeter("radiation", current, maximum)
end

function HUD.setBattery(current, maximum)
    maximum = maximum or 100
    setMeter("battery", current, maximum)
end

function HUD.setHunger(value)
    value = clamp(value, 0, 100)

    setProperty("hunger-fill", "width", formatNumber(value, 2) .. "%")
    setText("hunger-value", formatNumber(value))
end

function HUD.setThirst(value)
    value = clamp(value, 0, 100)

    setProperty("thirst-fill", "width", formatNumber(value, 2) .. "%")
    setText("thirst-value", formatNumber(value))
end

function HUD.setTemperature(celsius)
    setText("temperature-value", formatNumber(celsius, 1) .. "°C")
end

function HUD.setCondition(condition)
    setText("status-condition", condition)
end


-- HOTBAR


function HUD.setSelectedSlot(slot)
    slot = math.floor(slot)

    if slot < 1 or slot > 10 then
        return false
    end

    selectedSlot = slot

    for i = 1, 10 do
        local id = "slot-" .. i

        if i == selectedSlot then
            setProperty(id, "border", "3px " .. theme.color)
            setProperty(id, "background-color", "rgba(28, 33, 29, 205)")
        else
            setProperty(id, "border", "1px " .. theme.dim)
            setProperty(id, "background-color", "rgba(8, 13, 9, 205)")
        end
    end

    return true
end

function HUD.getSelectedSlot()
    return selectedSlot
end

function HUD.setSlotCount(slot, count)
    if slot < 1 or slot > 10 then
        return
    end

    local id = "slot-" .. slot .. "-count"

    if count == nil or count <= 0 then
        setText(id, "")
    else
        setText(id, tostring(count))
    end
end

function HUD.setSlotIcon(slot, svg)
    if slot < 1 or slot > 10 then
        return
    end

    setMarkup("slot-" .. slot .. "-item", svg or "")
end

function HUD.clearSlot(slot)
    if slot < 1 or slot > 10 then
        return
    end

    HUD.setSlotIcon(slot, "")
    HUD.setSlotCount(slot, 0)
end


-- CROSSHAIR


function HUD.setCrosshairCombat(combat)
    local color = combat and theme.danger or theme.color

    local svg

    if combat then
        svg = makeSvgStart("0 0 64 64", 64, 64) ..
            string.format([[
                <g fill="none" stroke="%s" stroke-width="2">
                    <circle cx="32" cy="32" r="21"/>
                    <path d="
                        M32 2 V17
                        M32 47 V62
                        M2 32 H17
                        M47 32 H62
                    "/>
                    <path d="M25 25 L39 39 M39 25 L25 39"/>
                </g>
                <circle cx="32" cy="32" r="3" fill="%s"/>
            </svg>
            ]], color, color)
    else
        svg = makeSvgStart("0 0 64 64", 64, 64) ..
            string.format([[
                <g fill="none" stroke="%s" stroke-width="2"
                   stroke-linecap="square">
                    <path d="M27 27 L37 37 M37 27 L27 37"
                          stroke-width="1.5"/>
                </g>
                <circle cx="32" cy="32" r="2" fill="%s"/>
            </svg>
            ]], color, theme.bright)
    end

    setMarkup("crosshair-art", svg)
end

function HUD.setCrosshairPulse(time)
    if time == 0 then
        setProperty("crosshair-art", "animation", "none")
    else
        setProperty("crosshair-art", "animation", time.." linear infinite reticle-pulse")
    end
end


-- COMPASS


function HUD.setHeading(degrees)
    degrees = normalizeHeading(degrees)

    -- Draw a moving compass tape instead of rotating the entire
    -- flex container. The centre of the tape represents the
    -- player's current heading.
    local html = {}

    for bearing = 0, 330, 30 do
        local relative = ((bearing - degrees + 540) % 360) - 180 + 5
        local x = (compassWidth / 2) + relative * compassPixelsPerDegree

        if x >= 5 and x <= compassWidth + 15 then
            local label = ({
                [0] = "N",
                [90] = "E",
                [180] = "S",
                [270] = "W"
            })[bearing] or tostring(bearing)

            local major = bearing % 90 == 0

            html[#html + 1] = string.format(
                '<div class="compass-mark%s" style="position:absolute; left:%.1fpx; top:%dpx;">%s</div>',
                major and " major" or "",
                x - 8,
                major and 9 or 13,
                label
            )
        end
    end

    setMarkup("compass-tape", table.concat(html))
end

function HUD.setCompassEnemies(enemies)
    local html = {}

    for _, enemy in ipairs(enemies or {}) do
        local bearing = normalizeHeading(enemy.bearing or 0)
        local relative = ((bearing + 540) % 360) - 180

        local x = (compassWidth / 2) + relative * compassPixelsPerDegree

        if x >= 0 and x <= compassWidth then
            html[#html + 1] = string.format(
                '<div style="position:absolute; left:%.1fpx; top:4px; width:6px; height:6px; background-color:%s; border-radius:3px;"/>',
                x - 3,
                theme.danger
            )
        end
    end

    setMarkup("compass-enemies", table.concat(html))
end


-- MINIMAP

local minimapVisible = true

function HUD.setMinimapVisible(visible)
    minimapVisible = not not visible

    -- The minimap panel is a normal block element, not a flex container.
    setProperty(
        "minimap-panel",
        "display",
        minimapVisible and "block" or "none"
    )

    return minimapVisible
end

function HUD.toggleMinimap()
    return HUD.setMinimapVisible(not minimapVisible)
end

function HUD.isMinimapVisible()
    return minimapVisible
end

function HUD.setMinimapCoordinates(x, z)
    setText(
        "minimap-coordinates",
        string.format("X: %.0f  Z: %.0f", x, z)
    )
end

function HUD.setMinimapLocation(location)
    setText("minimap-location", location)
end

function HUD.setMinimapScale(metres)
    setText("minimap-scale", tostring(metres) .. "m")
end

-- Markers use offsets relative to the player:
-- x = east/west, z = north/south.
-- Values are normalized to the minimap's visible radius.
function HUD.setMinimapMarkers(markers)
    local html = {
        makeSvgStart("0 0 200 200", 200, 200),

        string.format(
            '<circle cx="100" cy="100" r="%d" fill="#10150f" stroke="%s" stroke-width="1.5"/>',
            minimapRadius,
            theme.color
        ),

        '<circle cx="100" cy="100" r="56" fill="none" stroke="' ..
            theme.dim .. '" stroke-opacity=".35"/>',

        '<circle cx="100" cy="100" r="28" fill="none" stroke="' ..
            theme.dim .. '" stroke-opacity=".35"/>',

        '<path d="M100 15 V185 M15 100 H185" stroke="' ..
            theme.dim .. '" stroke-opacity=".3"/>'
    }

    for _, marker in ipairs(markers or {}) do
        local x = 100 + clamp(marker.x or 0, -1, 1) * minimapRadius
        local y = 100 + clamp(marker.z or 0, -1, 1) * minimapRadius

        local color = marker.color or theme.danger
        local radius = marker.radius or 3

        html[#html + 1] = string.format(
            '<circle cx="%.1f" cy="%.1f" r="%.1f" fill="%s"/>',
            x,
            y,
            radius,
            color
        )
    end

    -- Player marker
    html[#html + 1] = string.format(
        '<path d="M100 91 L106 108 L100 104 L94 108 Z" fill="%s"/>',
        theme.bright
    )

    html[#html + 1] = '</svg>'

    setMarkup("minimap-content", table.concat(html))
end


-- CHAT


function HUD.addChatMessage(message, sender, kind)
    local entry = {
        message = tostring(message or ""),
        sender = tostring(sender or "SYSTEM"),
        kind = kind or "system"
    }

    chatMessages[#chatMessages + 1] = entry

    while #chatMessages > chatLimit do
        table.remove(chatMessages, 1)
    end

    HUD.setChatMessages(chatMessages)
end

function HUD.setChatMessages(messages)
    chatMessages = messages or {}

    while #chatMessages > chatLimit do
        table.remove(chatMessages, 1)
    end

    local html = {}

    for _, entry in ipairs(chatMessages) do
        local sender = escapeAttribute(entry.sender)
        local message = escapeAttribute(entry.message)

        local color = theme.color

        if entry.kind == "warning" then
            color = theme.warning
        elseif entry.kind == "danger" then
            color = theme.danger
        end

        html[#html + 1] = string.format(
            '<div class="chat-line"><span style="color:%s; font-weight:bold; margin-right:5px;">%s</span><span>%s</span></div>',
            color,
            sender,
            message
        )
    end

    setMarkup("chat-messages", table.concat(html))
end

function HUD.clearChat()
    chatMessages = {}
    setMarkup("chat-messages", "")
end

-- NOTIFICATIONS

local function notificationId(index)
    return "notification-" .. index
end

local function hideNotificationElement(index)
    local id = notificationId(index)

    setClass(id, "visible", false)
    setClass(id, "shift-from-below", false)
    setVisible(id, false)
end

local function renderNotification(index, entry, animation)
    local id = notificationId(index)

    if not entry then
        hideNotificationElement(index)
        return
    end

    setText(id .. "-title", entry.sender)
    setText(id .. "-message", entry.message)

    -- Reset the element before making it visible. For a new notification,
    -- add the "visible" class on the next HUD update so RmlUi can calculate
    -- the initial RCSS state first.
    setClass(id, "visible", false)
    setClass(id, "shift-from-below", false)
    setVisible(id, true)

    if animation == "shift" then
        -- Keep the element in its hidden starting state, but offset it below
        -- its destination. The next HUD update reveals it and removes the
        -- offset class, giving RmlUi a clear transition from below to rest.
        setClass(id, "shift-from-below", true)
        entry.pendingAnimation = "show-shift"
    else
        entry.pendingAnimation = "show"
    end
end

local function compactNotifications()
    local oldSlots = notificationSlots
    local newSlots = {}

    -- Build a dense list. Do not use #notificationSlots because the old
    -- list may contain holes after notifications have exited.
    for i = 1, maxNotifications do
        local entry = oldSlots[i]

        if entry and not entry.exiting then
            local newIndex = #newSlots + 1
            newSlots[newIndex] = entry
            entry.wasShifted = (newIndex ~= i)
        end
    end

    -- Clear all visual slots first, avoiding stale classes from old occupants.
    for i = 1, maxNotifications do
        hideNotificationElement(i)
    end

    notificationSlots = newSlots

    for i = 1, maxNotifications do
        local entry = notificationSlots[i]

        if entry then
            renderNotification(i, entry, entry.wasShifted and "shift" or nil)
            entry.wasShifted = nil
        end
    end
end

local function fillNotificationSlots()
    while #notificationQueue > 0 do
        local freeSlot

        for i = 1, maxNotifications do
            if not notificationSlots[i] then
                freeSlot = i
                break
            end
        end

        if not freeSlot then
            break
        end

        local entry = table.remove(notificationQueue, 1)

        entry.remaining = entry.duration
        entry.exitRemaining = 0
        entry.exiting = false
        entry.pendingAnimation = nil

        notificationSlots[freeSlot] = entry
        renderNotification(freeSlot, entry)
    end
end

local function beginNotificationExit(index, entry)
    if entry.exiting then
        return
    end

    entry.exiting = true
    entry.pendingAnimation = nil
    entry.exitRemaining = notificationExitDuration

    -- Removing this class triggers the RCSS exit transition.
    setClass(notificationId(index), "visible", false)
end

-- Add a notification to the first available slot.
--
-- duration is optional and defaults to four seconds.
--
-- Example:
-- HUD.showNotification("NEW ITEM", "You found a rifle!")
-- HUD.showNotification("WARNING", "Low battery!", 6)

function HUD.showNotification(sender, message, duration)
    local entry = {
        sender = tostring(sender or ""),
        message = tostring(message or ""),
        duration = math.max(0.1, tonumber(duration) or notificationLifetime),
        remaining = 0,
        exitRemaining = 0,
        exiting = false,
        pendingAnimation = nil
    }

    notificationQueue[#notificationQueue + 1] = entry
    fillNotificationSlots()

    return true
end

-- Manually dismiss a notification by its current slot.
-- It still performs the RCSS exit transition.

function HUD.hideNotification(index)
    index = math.floor(tonumber(index) or 0)

    if index < 1 or index > maxNotifications then
        return false
    end

    local entry = notificationSlots[index]

    if not entry or entry.exiting then
        return false
    end

    beginNotificationExit(index, entry)
    return true
end

function HUD.hideAllNotifications()
    notificationSlots = {}
    notificationQueue = {}

    for i = 1, maxNotifications do
        hideNotificationElement(i)
    end
end

-- Call once per frame with delta time in seconds.
-- RmlUi advances the transitions; Lua only manages lifetimes and class changes.

function HUD.update(dt)
    dt = math.max(0, tonumber(dt) or 0)

    local needsCompaction = false

    for i = 1, maxNotifications do
        local entry = notificationSlots[i]

        if entry then
            -- Defer this class change until a later frame so RmlUi can observe
            -- the initial class state and animate from it.
            if entry.pendingAnimation == "show" then
                setClass(notificationId(i), "visible", true)
                entry.pendingAnimation = nil
            elseif entry.pendingAnimation == "show-shift" then
                setClass(notificationId(i), "visible", true)
                setClass(notificationId(i), "shift-from-below", false)
                entry.pendingAnimation = nil
            end

            if entry.exiting then
                entry.exitRemaining = entry.exitRemaining - dt

                if entry.exitRemaining <= 0 then
                    hideNotificationElement(i)
                    notificationSlots[i] = nil
                    needsCompaction = true
                end
            else
                entry.remaining = entry.remaining - dt

                if entry.remaining <= 0 then
                    beginNotificationExit(i, entry)
                end
            end
        end
    end

    if needsCompaction then
        compactNotifications()
        fillNotificationSlots()
    end
end


-- INTERACTION PROMPT


function HUD.showInteraction(key, text)
    setText("interaction-key", key or "E")
    setText("interaction-text", text or "INTERACT")
    setVisible("interaction-prompt", true)
end

function HUD.hideInteraction()
    setVisible("interaction-prompt", false)
end


--- INIT DEFAULT STATE

initialized = true

HUD.setTheme(theme.color, theme.bright, theme.dim)

HUD.setSelectedSlot(1)
HUD.setHealth(100, 100)
HUD.setRadiation(0, 100)
HUD.setStamina(100, 100)
HUD.setFatigue(0, 100)
HUD.setRadiation(0, 100)
HUD.setBattery(100, 100)
HUD.setHunger(100)
HUD.setThirst(100)
HUD.setTemperature(20.0)
HUD.setHeading(0)

HUD.setCrosshairCombat(false)
HUD.setCrosshairPulse(0)

HUD.hideAllNotifications()
HUD.showNotification("SYSTEM", "Game Loaded 1", 5.0)
HUD.showNotification("SYSTEM", "Game Loaded 2", 10.0)
HUD.showNotification("SYSTEM", "Game Loaded 3", 15.0)

HUD.setChatMessages({})

HUD.setMinimapVisible(false)

return HUD