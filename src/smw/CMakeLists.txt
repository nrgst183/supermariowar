add_executable(smw WIN32
	main.cpp

	ai.cpp
	AIBench.cpp
	AIDanger.cpp
	AIGoals.cpp
	AIInternal.h
	AIItems.cpp
	AIRoute.cpp
	AINav.cpp
	CpuDriver.cpp
	CrashReport.cpp
	CrashReport.h
	MatchHistory.cpp
	GameplayTheater.cpp
	GameplayTheaterDraw.cpp
	GameplayTheaterInternal.h
	AIObjects.cpp
	ai.h
	FPSLimiter.cpp
	FPSLimiter.h
	GSGameplay.cpp
	GSGameplay.h
	GSGameplayInternal.h
	GameplayCollisions.cpp
	GameplayDebug.cpp
	GameplayAutoTest.cpp
	GameplayDraw.cpp
	GameplayEffects.cpp
	GameplayCorrection.cpp
	GameplayInterpolation.cpp
	GameplayInterpolation.h
	GameplayMapObjects.cpp
	GameplayEdit.cpp
	GameplayEditDraw.cpp
	GameplayEditHistory.cpp
	GameplayEditInput.cpp
	GameplayEditInternal.h
	GameplayEditPause.cpp
	GameplayEditScreen.cpp
	GameplayEditScript.cpp
	GameplayEditTools.cpp
	GameplayPause.cpp
	GameplayPads.cpp
	NetOverlay.cpp
	NetOverlay.h
	GameplayScoreboard.cpp
	GameplaySetup.cpp
	GameplayTick.cpp
	GSMenu.cpp
	GSMenu.h
	GSMenuCodes.cpp
	MenuLook.cpp
	MenuLook.h
	Determinism.cpp
	NetSimPass.cpp
	Determinism.h
	MenuAutoTest.cpp
	MenuAutoTestEditors.cpp
	MenuAutoTestInternal.h
	MenuAutoTestMenus.cpp
	MenuAutoTestOnline.cpp
	MenuOnline.cpp
	MenuOnlineSeries.cpp
	MenuScript.cpp
	MenuStartGame.cpp
	GSSplashScreen.cpp
	GSSplashScreen.h
	ObjectContainer.cpp
	ObjectContainer.h
	objectgame.cpp
	objectgame.h
	objecthazard.cpp
	objecthazard.h
	player.cpp
	PlayerDraw.cpp
	PlayerKills.cpp
	PlayerMapCollision.cpp
	PlayerMovement.cpp
	PlayerPowerups.cpp
	player.h
	SimulationState.h
	world.cpp
	world.h

	../common/movingplatform.cpp
	../common/MovingPlatformCollision.cpp
	../common/movingplatform.h
)

add_subdirectory(player_components)
add_subdirectory(world)
add_subdirectory(menu)
add_subdirectory(gamemodes)
add_subdirectory(objects)
add_subdirectory(rollback)
add_subdirectory(ui)

# The Discord Activity's own code (platform/discord), as the Xbox's is in platform/xbox
if(SMW_DISCORD)
	add_subdirectory("${PROJECT_SOURCE_DIR}/platform/discord" "${PROJECT_BINARY_DIR}/platform/discord")
	# (its smaller data: packed again when data/ changed; the game linked again when the packed copy did)
	find_package(Python3 REQUIRED COMPONENTS Interpreter)
	set(SMW_DISCORD_DATA_STAMP "${PROJECT_BINARY_DIR}/data_packed.stamp")
	add_custom_target(smw_discord_data
		COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/platform/discord/pack_data.py" "${PROJECT_SOURCE_DIR}/data" "${SMW_WEB_DATA_DIR}" --stamp "${SMW_DISCORD_DATA_STAMP}"
		BYPRODUCTS "${SMW_DISCORD_DATA_STAMP}"
		COMMENT "Packing the Activity's data"
		VERBATIM)
	add_dependencies(smw smw_discord_data)
	set_property(TARGET smw APPEND PROPERTY LINK_DEPENDS "${SMW_DISCORD_DATA_STAMP}")
	# (its page beside the game, and the pictures of the loading screen it draws while the game downloads)
	set(SMW_DISCORD_MENU "${PROJECT_SOURCE_DIR}/data/gfx/packs/Classic/menu")
	add_custom_command(TARGET smw POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/platform/discord/web/activity.html" "$<TARGET_FILE_DIR:smw>/activity.html"
		COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:smw>/loading"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SMW_DISCORD_MENU}/menu_background.png" "${SMW_DISCORD_MENU}/menu_smw.png"
			"${SMW_DISCORD_MENU}/menu_version.png" "${SMW_DISCORD_MENU}/splash_credits.png" "${SMW_DISCORD_MENU}/menu_font_small.png"
			"$<TARGET_FILE_DIR:smw>/loading"
		VERBATIM)
endif()

target_compile_features(smw PUBLIC cxx_std_14)

# NO_NETWORK builds (Emscripten, Android) leave out the rollback netplay's
# ENet parts (see rollback/CMakeLists.txt); NetGame.cpp checks this define
if(NO_NETWORK)
	target_compile_definitions(smw PRIVATE NETWORK_DISABLED)
endif()

if (WIN32)
	# Add EXE icon on Windows
	target_sources(smw PRIVATE "${PROJECT_SOURCE_DIR}/resources/windows/smw.rc")
endif()

# The map and world editors, built in (editors/EditorLauncher.h); not on the web.
# On the Xbox they're worked with the controllers (and a USB keyboard and mouse if any)
if(NOT EMSCRIPTEN)
	target_sources(smw PRIVATE
		editors/CoEdit.cpp
		editors/CoEdit.h
		editors/EditorInput.cpp
		editors/EditorInput.h
		editors/EditorInputDraw.cpp
		editors/EditorInputEvents.cpp
		editors/EditorInputWindow.cpp
		editors/EditorInputInternal.h
		editors/EditorLauncher.cpp
		editors/EditorLauncher.h
		editors/EmbeddedLevelEditor.cpp
		editors/EmbeddedWorldEditor.cpp
	)
	target_compile_definitions(smw PRIVATE SMW_HAS_EDITORS)
endif()

#
# Dependencies
#

target_link_libraries(smw CommonFiles)

if(NOT EMSCRIPTEN AND NOT XBOXOG)
	target_link_libraries(smw smw_zlib)
endif()

target_link_libraries(smw toml11::toml11)

#
# Original Xbox: the .xbe, and a disc image with the game data
#

if(XBOXOG)
	target_sources(smw PRIVATE "${SDL3_XBOX_MAIN}")
	# A test disc: the game starts the determinism test (src/smw/Determinism.h) with the arguments
	# of tests/determinism/xbox_args.txt, comparing with the PC's checksums (reference.txt)
	option(SMW_XBOX_DETERMINISM_TEST "Xbox: a disc that runs the determinism test instead of the game" OFF)
	# The data deployed: a copy with names FATX takes (42 characters at most; the game shows them the
	# same: platform/xbox/fatx_data.py), made again (what changed) before every deploy. Its old long
	# names are taken out of the disc's folder too (deploying only adds files).
	set(smw_xbox_data_src "${PROJECT_SOURCE_DIR}/data")
	set(smw_xbox_disc_dir "${CMAKE_CURRENT_BINARY_DIR}/Build/supermariowar")
	find_package(Python3 COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND)
		set(smw_xbox_data "${CMAKE_CURRENT_BINARY_DIR}/xbox_data")
		add_custom_target(smw-xbox-data
			COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/platform/xbox/fatx_data.py"
				"${smw_xbox_data_src}" "${smw_xbox_data}" "${smw_xbox_disc_dir}"
			COMMENT "Xbox: the game data with FATX names (42 characters at most)"
			VERBATIM)
		add_dependencies(smw smw-xbox-data)
	else()
		message(WARNING "No Python 3: the Xbox's data is deployed as it is (names over 42 characters won't copy to FATX)")
		set(smw_xbox_data "${smw_xbox_data_src}")
	endif()
	set(smw_xbox_deploy "data=${smw_xbox_data}")
	if(SMW_XBOX_DETERMINISM_TEST)
		list(APPEND smw_xbox_deploy
			"smw_args.txt=${PROJECT_SOURCE_DIR}/tests/determinism/xbox_args.txt"
			"determinism=${PROJECT_SOURCE_DIR}/tests/determinism")
	endif()
	# A test disc: the game run with these arguments (an auto-play run, e.g. tests/xbox/memory_*.txt;
	# it shows the memory report at its end)
	set(SMW_XBOX_ARGS_FILE "" CACHE FILEPATH "Xbox: a disc that runs the game with these arguments (smw_args.txt on the disc)")
	if(SMW_XBOX_ARGS_FILE)
		list(APPEND smw_xbox_deploy "smw_args.txt=${SMW_XBOX_ARGS_FILE}" "xboxtest=${PROJECT_SOURCE_DIR}/tests/xbox"
			"determinism=${PROJECT_SOURCE_DIR}/tests/determinism")    #(tests/xbox/all_checks.txt's reference)
	endif()
	# A normal disc: a test disc's arguments left in the disc's folder from before would start its test
	# (deploying only adds files), so they go, and the disc image is made again
	if(NOT SMW_XBOX_ARGS_FILE AND NOT SMW_XBOX_DETERMINISM_TEST AND EXISTS "${smw_xbox_disc_dir}/smw_args.txt")
		message(STATUS "Removing a test disc's smw_args.txt from ${smw_xbox_disc_dir}")
		file(REMOVE "${smw_xbox_disc_dir}/smw_args.txt" "${CMAKE_CURRENT_BINARY_DIR}/XISO/supermariowar.iso")
		file(REMOVE_RECURSE "${smw_xbox_disc_dir}/xboxtest" "${smw_xbox_disc_dir}/determinism")
	endif()
	# The dashboard's icon for it (the title image) and its saves' (the default save image): the Windows
	# icon's (platform/xbox/make_title_images.py makes them from resources/icons/smw.ico)
	set(smw_xbox_image_build "${CMAKE_CURRENT_BINARY_DIR}/imagebuild.json")
	file(WRITE "${smw_xbox_image_build}" "{\n"
		"  \"titleImage\": \"${PROJECT_SOURCE_DIR}/platform/xbox/smw-titleimage.xbx\",\n"
		"  \"defaultSaveImage\": \"${PROJECT_SOURCE_DIR}/platform/xbox/smw-saveimage.xbx\"\n"
		"}\n")
	rxdk_add_xbe(smw
		TITLE_NAME "Super Mario War"
		TITLE_ID 0x534D0001
		STACK 1048576
		IMAGE_BUILD_JSON "${smw_xbox_image_build}"
		ISO
		ISO_NAME supermariowar
		DEPLOY ${smw_xbox_deploy}
	)
endif()

#
# Installation
#

install(TARGETS smw DESTINATION "${SMW_BINDIR}")

# install Linux desktop item and icons
if(${CMAKE_SYSTEM_NAME} MATCHES "Linux" AND NOT SMW_INSTALL_PORTABLE)
	configure_file("${PROJECT_SOURCE_DIR}/resources/linux/supermariowar.desktop.in"
		"${PROJECT_BINARY_DIR}/supermariowar.desktop" @ONLY)

	install(FILES "${PROJECT_BINARY_DIR}/supermariowar.desktop" DESTINATION "${SMW_DESKTOPDIR}")
	install(FILES "${PROJECT_SOURCE_DIR}/resources/icons/smw.xpm" DESTINATION "${SMW_PIXMAPDIR}")
	install(FILES "${PROJECT_SOURCE_DIR}/resources/icons/smw.png" DESTINATION "${SMW_ICONDIR}/32x32/apps/")
endif()
