local function append(name, text)
	local ok, error = host.append_file(name, text)
	assert(ok, error)
end

function on_compose(event)
	local text = event.text
	if text == "/save" or text:sub(1, 6) == "/save " then
		append("saved.txt", text:sub(7) .. "\n")
		plugin.log("Saved to saved.txt in the commands plugin folder")
		return false
	elseif text:sub(1, 6) == "/echo " then
		return text:sub(7)
	elseif text == "/deleted" then
		local list = host.read_file("deleted.txt")
		return list and list:gsub("\n$", "") or "Nothing was deleted yet."
	end
end

function on_deleted(event)
	return settings.keep_deleted
end

function on_update(event)
	if not settings.log_deleted or event.type ~= "message_deleted" then
		return
	end
	for _, item in ipairs(event.data.items or {}) do
		append("deleted.txt", string.format(
			"[account=%d peer=%s id=%d date=%d] %s\n",
			event.account, item.peer, item.id, item.date, item.text))
	end
end
