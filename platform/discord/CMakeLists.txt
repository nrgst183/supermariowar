# The Discord Activity (SMW_DISCORD): the web build, played in a Discord voice channel. See README.md.
#
# Its own code: the relay's WebSocket network (src/WebSocketTransport), its lobby (src/ActivityMenu),
# its match settings' widgets and its keys. The game's own code asks platform::discordActivity
# (src/common/Platform.h) where it differs.

target_sources(smw PRIVATE
	src/ActivityControls.h
	src/ActivityMenu.cpp
	src/ActivityWidgets.cpp
	src/ActivityWidgets.h
	src/WebSocketTransport.cpp
	src/WebSocketTransport.h
)
target_include_directories(smw PRIVATE src)
# (the keys: input.cpp, in the common files)
target_include_directories(CommonFiles PRIVATE src)
target_link_options(smw PRIVATE "-lwebsocket.js")

