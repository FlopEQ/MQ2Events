local mq = require('mq')
local ImGui = require('ImGui')

local appName = 'MQ2Events Manager'
local open = true
local shouldDraw = true

local events = {}
local selected = 0
local search = ''
local newName = ''
local statusText = ''
local pendingDelete = nil

local function safeCall(fn, fallback)
    local ok, value = pcall(fn)
    if ok and value ~= nil then return value end
    return fallback
end

local function pluginLoaded()
    return safeCall(function() return mq.TLO.Plugin('mq2events').IsLoaded() end, false) or false
end

local function charName()
    return tostring(safeCall(function() return mq.TLO.Me.Name() end, '') or '')
end

local function slash()
    return package.config:sub(1, 1)
end

local function configPath(name)
    return mq.configDir .. slash() .. name
end

local function fileExists(path)
    local f = io.open(path, 'r')
    if f then f:close() return true end
    return false
end

local function currentIniName()
    local me = charName()
    if me ~= '' then
        local charIni = ('MQ2Events_%s.ini'):format(me)
        if fileExists(configPath(charIni)) then
            return charIni
        end
    end
    return 'MQ2Events.ini'
end

local iniName = currentIniName()

local function selectedEvent()
    if selected < 1 or selected > #events then return nil end
    return events[selected]
end

local function trim(s)
    return (s or ''):match('^%s*(.-)%s*$')
end

local function validEventName(name)
    name = trim(name)
    return name ~= '' and #name < 25 and not name:find('[%[%]\r\n]')
end

local function sortEvents()
    table.sort(events, function(a, b) return a.name:lower() < b.name:lower() end)
end

local function loadEvents()
    events = {}
    selected = 0
    local path = configPath(iniName)
    local f = io.open(path, 'r')
    if not f then
        statusText = ('No INI found yet: %s'):format(iniName)
        return
    end

    local current = nil
    for line in f:lines() do
        local section = line:match('^%s*%[([^%]]+)%]%s*$')
        if section then
            if section:lower() ~= 'settings' then
                current = { name = section, enabled = true, trigger = '', command = '', cooldown = 0 }
                table.insert(events, current)
            else
                current = nil
            end
        elseif current then
            local key, value = line:match('^%s*([^=]+)%s*=%s*(.*)$')
            if key then
                key = trim(key):lower()
                value = value or ''
                if key == 'enabled' then
                    current.enabled = not (value == '0' or value:lower() == 'false' or value:lower() == 'off')
                elseif key == 'trigger' then
                    current.trigger = value
                elseif key == 'command' then
                    current.command = value
                elseif key == 'cooldown' then
                    current.cooldown = math.max(0, tonumber(value) or 0)
                end
            end
        end
    end
    f:close()

    sortEvents()
    if #events > 0 then selected = 1 end
    statusText = ('Loaded %d event(s) from %s'):format(#events, iniName)
end

local function writeEvents()
    sortEvents()
    local path = configPath(iniName)
    local f, err = io.open(path, 'w')
    if not f then
        statusText = 'Failed to save INI: ' .. tostring(err)
        return false
    end

    for _, event in ipairs(events) do
        f:write(('[%s]\n'):format(event.name))
        f:write(('enabled=%s\n'):format(event.enabled and '1' or '0'))
        f:write(('trigger=%s\n'):format(event.trigger or ''))
        f:write(('command=%s\n'):format(event.command or ''))
        f:write(('cooldown=%d\n\n'):format(math.max(0, tonumber(event.cooldown) or 0)))
    end
    f:close()
    statusText = ('Saved %s'):format(iniName)
    return true
end

local function reloadPluginEvents()
    if pluginLoaded() then
        mq.cmd('/event load')
        statusText = 'Saved and reloaded MQ2Events.'
    else
        statusText = 'Saved. MQ2Events is not loaded.'
    end
end

local function saveAndReload()
    if writeEvents() then
        reloadPluginEvents()
    end
end

local function addEvent()
    local name = trim(newName)
    if not validEventName(name) then
        statusText = 'Event names must be 1-24 chars and cannot contain brackets.'
        return
    end

    for i, event in ipairs(events) do
        if event.name:lower() == name:lower() then
            selected = i
            statusText = 'That event already exists.'
            return
        end
    end

    table.insert(events, { name = name, enabled = true, trigger = '', command = '', cooldown = 0 })
    sortEvents()
    for i, event in ipairs(events) do
        if event.name == name then selected = i break end
    end
    newName = ''
    saveAndReload()
end

local function deleteSelected()
    if not pendingDelete then return end
    for i, event in ipairs(events) do
        if event.name == pendingDelete then
            table.remove(events, i)
            if selected > #events then selected = #events end
            if selected < 1 and #events > 0 then selected = 1 end
            break
        end
    end
    pendingDelete = nil
    saveAndReload()
end

local function eventMatches(event)
    if search == '' then return true end
    local needle = search:lower()
    return event.name:lower():find(needle, 1, true)
        or (event.trigger or ''):lower():find(needle, 1, true)
        or (event.command or ''):lower():find(needle, 1, true)
end

local function drawTopBar()
    ImGui.Text('INI:')
    ImGui.SameLine()
    ImGui.TextColored(0.4, 0.8, 1.0, 1.0, iniName)

    ImGui.SameLine()
    if ImGui.Button('Use Shared') then
        iniName = 'MQ2Events.ini'
        loadEvents()
    end

    ImGui.SameLine()
    if ImGui.Button('Use Character') then
        local me = charName()
        if me ~= '' then
            iniName = ('MQ2Events_%s.ini'):format(me)
            loadEvents()
        else
            statusText = 'No current character name available.'
        end
    end

    ImGui.SameLine()
    if ImGui.Button('Refresh') then loadEvents() end

    ImGui.SameLine()
    if ImGui.Button('Save + Reload') then saveAndReload() end

    ImGui.SameLine()
    if ImGui.Button('Start Events') then
        mq.cmd('/event on')
        statusText = 'Global MQ2Events enabled. Closing this GUI will not disable events.'
    end

    ImGui.SameLine()
    if ImGui.Button('Stop Events') then
        mq.cmd('/event off')
        statusText = 'Global MQ2Events disabled.'
    end

    ImGui.SameLine()
    ImGui.TextDisabled('Closing this window does not turn events off.')
end

local function drawEventList()
    ImGui.Text('Events')
    search = ImGui.InputText('Search##eventssearch', search)

    local listHeight = ImGui.GetContentRegionAvailVec().y - 72
    if listHeight < 120 then listHeight = 120 end

    if ImGui.BeginChild('##eventlist', 260, listHeight, true) then
        for i, event in ipairs(events) do
            if eventMatches(event) then
                local label = ('%s %s##event%d'):format(event.enabled and '[on]' or '[off]', event.name, i)
                if ImGui.Selectable(label, selected == i) then
                    selected = i
                end
            end
        end
    end
    ImGui.EndChild()

    newName = ImGui.InputText('New event##newname', newName)
    if ImGui.Button('Add Event') then addEvent() end
end

local function drawEditor()
    local event = selectedEvent()
    if not event then
        ImGui.TextWrapped('Select an event, or create a new one.')
        return
    end

    ImGui.TextColored(0.4, 0.8, 1.0, 1.0, event.name)
    ImGui.SameLine()
    local enabledChanged = false
    event.enabled, enabledChanged = ImGui.Checkbox('Enabled##selectedevent', event.enabled)
    if enabledChanged then saveAndReload() end

    ImGui.SameLine()
    if ImGui.Button('Delete') then
        pendingDelete = event.name
        ImGui.OpenPopup('Delete Event?')
    end

    if ImGui.BeginPopupModal('Delete Event?', nil, ImGuiWindowFlags.AlwaysAutoResize) then
        ImGui.TextWrapped(('Delete event "%s"?'):format(pendingDelete or ''))
        ImGui.Separator()
        if ImGui.Button('Yes, delete', 120, 0) then
            deleteSelected()
            ImGui.CloseCurrentPopup()
        end
        ImGui.SameLine()
        if ImGui.Button('No', 80, 0) then
            pendingDelete = nil
            ImGui.CloseCurrentPopup()
        end
        ImGui.EndPopup()
    end

    ImGui.Separator()

    ImGui.SetNextItemWidth(120)
    local cooldown = math.max(0, tonumber(event.cooldown) or 0)
    local newCooldown, cooldownChanged = ImGui.InputInt('Cooldown seconds##cooldown', cooldown, 1, 10)
    if cooldownChanged then
        event.cooldown = math.max(0, newCooldown or 0)
    end
    ImGui.SameLine()
    ImGui.TextDisabled('0 = no cooldown')

    ImGui.TextWrapped('Trigger text')
    event.trigger = ImGui.InputTextMultiline('##trigger', event.trigger or '', -1, 92)

    ImGui.TextWrapped('Command to run')
    event.command = ImGui.InputTextMultiline('##command', event.command or '', -1, 92)

    if ImGui.Button('Save Event + Reload') then saveAndReload() end
    ImGui.SameLine()
    if ImGui.Button('Test Command') then
        if event.command and event.command ~= '' then
            mq.cmd(event.command)
        else
            statusText = 'No command set for this event.'
        end
    end
end

local function drawGui()
    ImGui.SetNextWindowSize(900, 560, ImGuiCond.FirstUseEver)
    open, shouldDraw = ImGui.Begin(appName, open)
    if not shouldDraw then
        ImGui.End()
        return
    end

    if not pluginLoaded() then
        ImGui.TextColored(1.0, 0.45, 0.25, 1.0, 'MQ2Events is not loaded.')
        ImGui.SameLine()
        if ImGui.Button('Load Plugin') then mq.cmd('/plugin mq2events') end
        ImGui.Separator()
    end

    drawTopBar()
    ImGui.Separator()

    if statusText ~= '' then
        ImGui.TextWrapped(statusText)
        ImGui.Separator()
    end

    if ImGui.BeginTable('##layout', 2, bit32.bor(ImGuiTableFlags.Resizable, ImGuiTableFlags.BordersInnerV)) then
        ImGui.TableSetupColumn('List', ImGuiTableColumnFlags.WidthFixed, 285)
        ImGui.TableSetupColumn('Editor')
        ImGui.TableNextRow()
        ImGui.TableNextColumn()
        drawEventList()
        ImGui.TableNextColumn()
        drawEditor()
        ImGui.EndTable()
    end

    ImGui.End()
end

loadEvents()
mq.imgui.init('mq2events_gui', drawGui)

while open do
    mq.delay(100)
end
