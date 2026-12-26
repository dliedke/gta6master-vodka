cmake_minimum_required(VERSION 3.24)
project(gta6master LANGUAGES C CXX)

include(CTest)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Use a Windows x64 toolchain.")
endif()

include(FetchContent)
set(imgui_archive "https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.92.6")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/imgui-v1.92.6.tar.gz")
    set(imgui_archive "${CMAKE_CURRENT_SOURCE_DIR}/imgui-v1.92.6.tar.gz")
endif()
FetchContent_Declare(imgui
    URL "${imgui_archive}"
    URL_HASH SHA256=5B17C01F69545BDE732B14936D89CE0F508ADB83E8B56FA82448371845172BC3
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
set(minhook_archive "https://codeload.github.com/TsudaKageyu/minhook/tar.gz/refs/tags/v1.3.4")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/minhook-v1.3.4.tar.gz")
    set(minhook_archive "${CMAKE_CURRENT_SOURCE_DIR}/minhook-v1.3.4.tar.gz")
endif()
FetchContent_Declare(minhook
    URL "${minhook_archive}"
    URL_HASH SHA256=1AEBEAE4CA898330C507860ACC2FCA2EB335FE446A3A2B8444C3BF8B2660A14E
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
FetchContent_MakeAvailable(imgui minhook)

set(lua_archive "https://www.lua.org/ftp/lua-5.4.8.tar.gz")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/lua-5.4.8.tar.gz")
    set(lua_archive "${CMAKE_CURRENT_SOURCE_DIR}/lua-5.4.8.tar.gz")
endif()
FetchContent_Declare(lua54
    URL "${lua_archive}"
    URL_HASH SHA256=4F18DDAE154E793E46EEAB727C59EF1C0C0C2B744E7B94219710D76F530629AE
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
FetchContent_GetProperties(lua54)
if(NOT lua54_POPULATED)
    if(POLICY CMP0169)
        cmake_policy(PUSH)
        cmake_policy(SET CMP0169 OLD)
    endif()
    FetchContent_Populate(lua54)
    if(POLICY CMP0169)
        cmake_policy(POP)
    endif()
endif()
set(lua54_source_dir "${lua54_SOURCE_DIR}/src")
set(lua54_sources
    lapi.c lcode.c lctype.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c lmem.c
    lobject.c lopcodes.c lparser.c lstate.c lstring.c ltable.c ltm.c lundump.c
    lvm.c lzio.c lauxlib.c lbaselib.c lmathlib.c lstrlib.c ltablib.c lutf8lib.c
)
list(TRANSFORM lua54_sources PREPEND "${lua54_source_dir}/")
add_library(lua54 STATIC ${lua54_sources})
target_include_directories(lua54 PUBLIC "${lua54_source_dir}")
set_target_properties(lua54 PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
set_property(TARGET lua54 PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET minhook PROPERTY MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}")
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

add_library(gta6master_i18n STATIC src/i18n.cpp)
target_link_libraries(gta6master_i18n PRIVATE advapi32)

# Version details for the three binaries, from the version name in src/updater.hpp.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/updater.hpp)
file(READ src/updater.hpp updater_header)
if(NOT updater_header MATCHES "version_name\\[\\] = L\"(v([0-9]+)\\.([0-9]+))\"")
    message(FATAL_ERROR "updater::version_name was not found in src/updater.hpp.")
endif()
set(VERSION_NAME "${CMAKE_MATCH_1}")
set(VERSION_NUMBERS "${CMAKE_MATCH_2},${CMAKE_MATCH_3},0,0")
function(add_version_info target file filetype description)
    set(VERSION_FILE "${file}")
    set(VERSION_FILETYPE "${filetype}")
    set(VERSION_DESCRIPTION "${description}")
    configure_file(src/version.rc.in "${CMAKE_BINARY_DIR}/version/${target}.rc" @ONLY)
    target_sources(${target} PRIVATE "${CMAKE_BINARY_DIR}/version/${target}.rc")
endfunction()

add_executable(gta6master_app WIN32 src/loader_gui.cpp src/updater.cpp src/zip.cpp src/app_icon.rc)
set_target_properties(gta6master_app PROPERTIES OUTPUT_NAME gta6trainer)
target_link_libraries(gta6master_app PRIVATE comctl32 shell32 winhttp bcrypt gta6master_i18n)
add_executable(gta6master_cli src/loader.cpp src/app_icon.rc)
set_target_properties(gta6master_cli PROPERTIES OUTPUT_NAME gta6trainer-cli)
add_library(gta6master_module SHARED src/app.cpp src/native_invoker.cpp src/game_features.cpp src/logger.cpp src/lua_scripts.cpp
    src/process_memory.cpp src/saved_locations.cpp src/world_features.cpp src/trainer_features.cpp src/player_progress.cpp
    src/vehicle_spawn.cpp src/vehicle_paint.cpp src/super_jump.cpp src/body_controls.cpp src/body_shape.cpp src/noclip.cpp src/script_hook.cpp src/code_patch.cpp src/focus_lock.cpp src/game_speed_hook.cpp src/fault_guard.cpp src/host_input.cpp src/pad_filter.cpp
    src/snow.cpp src/snow_contacts.cpp src/snow_rain.cpp src/snow_render.cpp src/snow_tracks.cpp src/menu_search.cpp src/pad_navigation.cpp
    src/property_catalog.cpp src/property_book.cpp src/property_shop.cpp src/phone_shop.cpp
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
)
set_target_properties(gta6master_module PROPERTIES OUTPUT_NAME gta6trainer)
target_include_directories(gta6master_module PRIVATE "${imgui_SOURCE_DIR}")
# The ImGui item hooks drive the menu search (src/menu_search.cpp).
target_compile_definitions(gta6master_module PRIVATE IMGUI_ENABLE_TEST_ENGINE
    # The menu feeds ImGui its own merged pad (XInput plus the game's GameInput pad, src/app.cpp).
    IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
target_link_libraries(gta6master_module PRIVATE d3d11 d3dcompiler dxguid dxgi dwmapi minhook lua54 gta6master_i18n)
add_version_info(gta6master_app gta6trainer.exe VFT_APP "GTA VI Trainer loader")
add_version_info(gta6master_cli gta6trainer-cli.exe VFT_APP "GTA VI Trainer command line loader")
add_version_info(gta6master_module gta6trainer.dll VFT_DLL "GTA VI Trainer menu")
add_dependencies(gta6master_app gta6master_module)
add_dependencies(gta6master_cli gta6master_module)

if(BUILD_TESTING)
    target_compile_definitions(gta6master_module PRIVATE GTA6MASTER_TESTING=1)
endif()

install(TARGETS gta6master_app gta6master_cli gta6master_module RUNTIME DESTINATION .)
install(FILES README.md 使用说明.txt LICENSE DESTINATION .)
install(FILES docs/README.zh-CN.md docs/README.de.md docs/README.fr.md docs/README.es.md
    docs/README.it.md docs/README.pt-BR.md docs/README.nl.md docs/README.ja.md docs/README.ar.md
    docs/lua-scripting.md docs/lua-scripting.zh-CN.md
    DESTINATION docs)
install(FILES analysis/pc-modifier-review.md analysis/pc-config-xrefs.tsv
    analysis/native-analysis-scarlett-1.0.2.1.md
    analysis/menu-feature-comparison.md
    analysis/ps5-feature-port.md analysis/native-handlers-scarlett-1.0.2.1.tsv
    analysis/vehicle-spawn-scarlett.md analysis/weapon-acquisition-scarlett.md
    analysis/ps5-weapon-catalog.csv
    DESTINATION analysis)
install(FILES examples/quick_actions.lua DESTINATION examples)
install(FILES examples/native_invoke.lua DESTINATION examples)
install(FILES examples/position_probe.lua DESTINATION examples)
install(FILES examples/trainer_options.lua DESTINATION examples)
install(FILES "${imgui_SOURCE_DIR}/LICENSE.txt" DESTINATION . RENAME LICENSE-Dear-ImGui.txt)
install(FILES "${minhook_SOURCE_DIR}/LICENSE.txt" DESTINATION . RENAME LICENSE-MinHook.txt)
install(FILES LICENSE-Lua-5.4.txt LICENSE-Kerosene.txt DESTINATION .)

if(BUILD_TESTING)
    add_executable(victory-gta6master-test-host WIN32 tests/host.cpp)
    add_executable(gta6master_native_context_test tests/native_context.cpp)
    target_include_directories(gta6master_native_context_test PRIVATE src)
    add_test(NAME native_call_context_limits COMMAND gta6master_native_context_test)
    add_executable(gta6master_focus_lock_test tests/focus_lock.cpp src/focus_lock.cpp)
    target_include_directories(gta6master_focus_lock_test PRIVATE src)
    target_link_libraries(gta6master_focus_lock_test PRIVATE minhook)
    add_test(NAME focus_lock_filters_only_focus_drain COMMAND gta6master_focus_lock_test)
    add_executable(gta6master_game_speed_hook_test tests/game_speed_hook.cpp src/game_speed_hook.cpp src/code_patch.cpp)
    target_include_directories(gta6master_game_speed_hook_test PRIVATE src)
    add_test(NAME game_speed_hook_scales_only_game_timers COMMAND gta6master_game_speed_hook_test)
    add_executable(gta6master_script_hook_test tests/script_hook.cpp src/script_hook.cpp src/code_patch.cpp)
    target_include_directories(gta6master_script_hook_test PRIVATE src)
    add_test(NAME script_hook_runs_once_inside_scripts COMMAND gta6master_script_hook_test)
    add_executable(gta6master_noclip_keys_test tests/noclip_keys.cpp)
    target_include_directories(gta6master_noclip_keys_test PRIVATE src)
    add_test(NAME noclip_keys_ignore_the_hotkey COMMAND gta6master_noclip_keys_test)
    add_executable(gta6master_money_limits_test tests/money_limits.cpp)
    target_include_directories(gta6master_money_limits_test PRIVATE src)
    add_test(NAME money_limits_raise_and_restore COMMAND gta6master_money_limits_test)
    add_executable(gta6master_body_controls_test tests/body_controls.cpp src/body_controls.cpp)
    target_include_directories(gta6master_body_controls_test PRIVATE src)
    add_test(NAME body_controls_hold_and_restore COMMAND gta6master_body_controls_test)
    add_executable(gta6master_property_catalog_test tests/property_catalog.cpp src/property_catalog.cpp
        src/property_book.cpp)
    target_include_directories(gta6master_property_catalog_test PRIVATE src)
    add_test(NAME property_catalog_and_book COMMAND gta6master_property_catalog_test)
    add_executable(gta6master_fault_guard_test tests/fault_guard.cpp src/fault_guard.cpp)
    target_include_directories(gta6master_fault_guard_test PRIVATE src)
    add_test(NAME fault_guard_unwinds_before_returning_fault COMMAND gta6master_fault_guard_test)
    add_executable(gta6master_menu_search_test tests/menu_search.cpp src/menu_search.cpp src/pad_navigation.cpp
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp")
    target_include_directories(gta6master_menu_search_test PRIVATE src "${imgui_SOURCE_DIR}")
    target_compile_definitions(gta6master_menu_search_test PRIVATE IMGUI_ENABLE_TEST_ENGINE)
    add_test(NAME menu_search_indexes_and_finds_widgets COMMAND gta6master_menu_search_test)
    add_executable(gta6master_pad_navigation_test tests/pad_navigation.cpp src/pad_navigation.cpp
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp")
    target_include_directories(gta6master_pad_navigation_test PRIVATE src "${imgui_SOURCE_DIR}")
    add_test(NAME pad_navigation_paces_and_glides COMMAND gta6master_pad_navigation_test)
    add_executable(gta6master_zip_test tests/zip.cpp src/zip.cpp)
    target_include_directories(gta6master_zip_test PRIVATE src)
    add_test(NAME zip_extracts_and_rejects_bad_packages COMMAND gta6master_zip_test)
    add_executable(gta6master_updater_test tests/updater.cpp src/updater.cpp src/zip.cpp)
    target_include_directories(gta6master_updater_test PRIVATE src)
    target_link_libraries(gta6master_updater_test PRIVATE winhttp bcrypt)
    add_test(NAME updater_parses_releases_and_installs COMMAND gta6master_updater_test)
    add_executable(gta6master_snow_tracks_test tests/snow_tracks.cpp src/snow_tracks.cpp)
    target_include_directories(gta6master_snow_tracks_test PRIVATE src)
    add_test(NAME snow_tracks_follow_feet_and_wheels COMMAND gta6master_snow_tracks_test)
    add_executable(gta6master_snow_rain_test tests/snow_rain.cpp src/snow_rain.cpp)
    target_include_directories(gta6master_snow_rain_test PRIVATE src)
    target_link_libraries(gta6master_snow_rain_test PRIVATE minhook)
    add_test(NAME snow_rain_only_hides_the_rain COMMAND gta6master_snow_rain_test)
    add_executable(gta6master_native_build_test tests/native_build.cpp src/pad_filter.cpp src/process_memory.cpp
        src/fault_guard.cpp)
    target_include_directories(gta6master_native_build_test PRIVATE src)
    target_link_libraries(gta6master_native_build_test PRIVATE minhook)
    add_test(NAME native_build_is_hooked_next_to_tequila COMMAND gta6master_native_build_test)
    add_executable(gta6master_snow_test tests/snow.cpp src/snow_render.cpp src/snow_tracks.cpp)
    target_link_libraries(gta6master_snow_test PRIVATE minhook d3d12 d3dcompiler dxguid)
    add_test(NAME snow_draws_and_leaves_nothing_behind COMMAND gta6master_snow_test)
    set_tests_properties(snow_draws_and_leaves_nothing_behind PROPERTIES TIMEOUT 120)
    add_test(NAME load_menu_and_unload
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke.ps1"
            "$<TARGET_FILE:gta6master_cli>" "$<TARGET_FILE:victory-gta6master-test-host>")
    set_tests_properties(load_menu_and_unload PROPERTIES TIMEOUT 80)
    add_test(NAME gui_loader_attach_and_detach
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_smoke.ps1"
            "$<TARGET_FILE:gta6master_app>" "$<TARGET_FILE:gta6master_cli>"
            "$<TARGET_FILE:victory-gta6master-test-host>")
    set_tests_properties(gui_loader_attach_and_detach PROPERTIES TIMEOUT 180)
    # Both open windows and inject, so "ctest -j" runs them one after the other.
    set_tests_properties(load_menu_and_unload gui_loader_attach_and_detach PROPERTIES RESOURCE_LOCK injection)
endif()

# How the solution looks in Visual Studio (tools/open-vs2026.cmd). Nothing here changes the release binaries.
if(CMAKE_GENERATOR MATCHES "Visual Studio")
    set_property(GLOBAL PROPERTY USE_FOLDERS ON)
    set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT gta6master_app)
    # A debugged loader must not replace itself with the latest release.
    set_target_properties(gta6master_app PROPERTIES VS_DEBUGGER_ENVIRONMENT "GTA6MASTER_NO_UPDATE_CHECK=1")

    # The loader and the DLL are both named gta6trainer: without this they overwrite each other's symbols.
    set_target_properties(gta6master_module PROPERTIES PDB_NAME gta6trainer-dll)

    file(GLOB ide_headers CONFIGURE_DEPENDS src/*.hpp src/*.inc)
    file(GLOB ide_languages CONFIGURE_DEPENDS src/lang/*.inc)
    target_sources(gta6master_module PRIVATE ${ide_headers} ${ide_languages})
    target_sources(gta6master_app PRIVATE src/updater.hpp src/zip.hpp src/ipc.hpp src/process_windows.hpp)
    target_sources(gta6master_cli PRIVATE src/ipc.hpp src/game_image.hpp src/process_windows.hpp)
    target_sources(gta6master_i18n PRIVATE src/i18n.hpp src/translations.inc ${ide_languages})
    source_group("Header Files" FILES ${ide_headers})
    source_group("Languages" FILES ${ide_languages})
    source_group("Dear ImGui" REGULAR_EXPRESSION "/imgui[^/]*-src/")

    set_target_properties(lua54 minhook PROPERTIES FOLDER "Dependencies")
    if(BUILD_TESTING)
        get_property(ide_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
        list(FILTER ide_targets INCLUDE REGEX "_test$|-test-host$")
        set_target_properties(${ide_targets} PROPERTIES FOLDER "Tests")
    endif()
endif()
