add_library(fdv_gui_dialogs STATIC
    begin_recording.cpp
    dlg_filter.cpp
    dlg_options.cpp
    dlg_setup_wizard.cpp
    freedv_reporter.cpp
    ReporterMap.cpp
    QrzPanel.cpp
    log_entry.cpp
    monitor_volume_adj.cpp
    tot_warning.cpp)

target_include_directories(fdv_gui_dialogs PRIVATE ${CODEC2_INCLUDE_DIRS} ${CMAKE_CURRENT_SOURCE_DIR}/../.. ${CMAKE_CURRENT_BINARY_DIR}/../..)

target_link_libraries(fdv_gui_dialogs PUBLIC samplerate fdv_gui_controls fdv_audio_pipeline_extra)

if(WIN32)
    target_link_libraries(fdv_gui_dialogs PUBLIC winhttp xmllite shlwapi advapi32 windowscodecs)
    if(TARGET wx::webview)
        target_link_libraries(fdv_gui_dialogs PUBLIC wx::webview)
        target_compile_definitions(fdv_gui_dialogs PRIVATE HORIZON_WEB_MAP)
    endif()
endif()

# Pi 500 patch: QRZ on Linux, through the desktop keyring (libsecret) and
# libcurl. Without both, Linux builds exactly as before, QRZ switched off.
if(UNIX AND NOT APPLE)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(HORIZON_LIBSECRET IMPORTED_TARGET libsecret-1)
        pkg_check_modules(HORIZON_LIBCURL IMPORTED_TARGET libcurl)
    endif()
    if(HORIZON_LIBSECRET_FOUND AND HORIZON_LIBCURL_FOUND)
        target_link_libraries(fdv_gui_dialogs PUBLIC PkgConfig::HORIZON_LIBSECRET PkgConfig::HORIZON_LIBCURL)
        target_compile_definitions(fdv_gui_dialogs PRIVATE HORIZON_QRZ_LINUX)
        message(STATUS "Horizon QRZ: ENABLED on Linux (keyring via libsecret, HTTPS via libcurl)")
    else()
        message(STATUS "Horizon QRZ: DISABLED on Linux (needs libsecret-1-dev and libcurl4-openssl-dev)")
    endif()
endif()

target_compile_options(fdv_gui_dialogs PRIVATE ${WARNINGS_AS_ERRORS_FLAGS})

if(HAMLIB_ADD_DEPENDENCY)
add_dependencies(fdv_gui_dialogs hamlib)
endif(HAMLIB_ADD_DEPENDENCY)

if(BOOTSTRAP_WXWIDGETS)
    add_dependencies(fdv_gui_dialogs wx::core wx::base wx::aui wx::html wx::net wx::adv wx::propgrid)
    target_compile_definitions(fdv_gui_dialogs PRIVATE ${WXBUILD_BUILD_DEFS})
    target_include_directories(fdv_gui_dialogs PRIVATE ${WXBUILD_INCLUDES})
endif(BOOTSTRAP_WXWIDGETS)
