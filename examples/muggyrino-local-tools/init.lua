c2.register_command("/muggyrino-local", function(ctx)
    ctx.channel:add_system_message("MuggyRino Local Tools is enabled.")
end)

c2.windows:on_channelview_context_menu_requested(function(ctx)
    local channel = ctx.channel
    if not channel or not channel:is_valid() then
        return
    end

    local timestamp = ctx.message.server_received_time
    if timestamp <= 0 then
        timestamp = ctx.message.parse_time
    end
    if timestamp <= 0 then
        return
    end

    local local_time = c2.DateTime.from_unix_milliseconds(timestamp):to_local()
    ctx.menu:add_action("Show local message time", function()
        if channel:is_valid() then
            channel:add_system_message("Message time: " .. local_time:to_iso_string_without_ms())
        end
    end)
end)
