local read = {
	["messages.readHistory"] = true,
	["channels.readHistory"] = true,
	["messages.readMentions"] = true,
	["messages.readReactions"] = true,
	["messages.readMessageContents"] = true,
	["channels.readMessageContents"] = true,
	["messages.readEncryptedHistory"] = true,
	["messages.readDiscussion"] = true,
	["messages.readPollVotes"] = true,
	["messages.readSavedHistory"] = true,
	["stories.readStories"] = true,
}

local typing = {
	["messages.setTyping"] = true,
	["messages.setEncryptedTyping"] = true,
}

function on_request(event)
	local method = event.method
	if settings.read and read[method] then
		return "drop"
	elseif settings.typing and typing[method] then
		return "drop"
	elseif settings.online and method == "account.updateStatus" then
		return "drop"
	end
end
