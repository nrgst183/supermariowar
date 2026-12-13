# Emscripten config
#
set(CMAKE_EXECUTABLE_SUFFIX ".html")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -s USE_ZLIB=1")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -s USE_ZLIB=1")
# The data the page downloads: data/, or (the Discord Activity) its smaller copy (platform/discord)
if(NOT SMW_WEB_DATA_DIR)
	set(SMW_WEB_DATA_DIR "${CMAKE_SOURCE_DIR}/data")
endif()
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -s ALLOW_MEMORY_GROWTH=1 --preload-file ${SMW_WEB_DATA_DIR}@data")
