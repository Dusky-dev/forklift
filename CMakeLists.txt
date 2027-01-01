cmake_minimum_required(VERSION 3.21)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

project(forklift
        VERSION 2.1.0
        LANGUAGES CXX)

include(GNUInstallDirs)
include(StandardProjectSettings)
include(CompilerWarnings)
include(EnableCcache)
include(Linker)
include(Sanitizers)

if(BUILD_TESTING)
    include(CTest)
endif()

find_package(PkgConfig REQUIRED)
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets Qml Quick QuickControls2 Network Concurrent LinguistTools)
find_package(AppStreamQt 1.0 REQUIRED)
pkg_check_modules(LIBALPM REQUIRED IMPORTED_TARGET libalpm>=15.0.0)
# reads single entries of pacman's file lists; libalpm depends on it anyway
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)

qt_standard_project_setup(REQUIRES 6.10 I18N_SOURCE_LANGUAGE en)
qt_policy(SET QTP0004 NEW)

include(CPM)
CPMAddPackage(
    NAME rapidyaml
    GITHUB_REPOSITORY biojppm/rapidyaml
    GIT_TAG v0.16.0
    EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
    NAME fmt
    GITHUB_REPOSITORY fmtlib/fmt
    GIT_TAG 12.2.0
    EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
    NAME spdlog
    GITHUB_REPOSITORY gabime/spdlog
    GIT_TAG v1.17.0
    EXCLUDE_FROM_ALL YES
)
# header-only, its CMakeLists builds tests and examples
CPMAddPackage(
    NAME rapidjson
    GITHUB_REPOSITORY Tencent/rapidjson
    GIT_TAG 24b5e7a8b27f42fa16b96fc70aade9106cf7102f
    DOWNLOAD_ONLY YES
)
CPMAddPackage(
    NAME pfr
    GITHUB_REPOSITORY boostorg/pfr
    GIT_TAG boost-1.92.0
    EXCLUDE_FROM_ALL YES
    OPTIONS "BUILD_TESTING OFF"
)
# Only the header is used, its CMakeLists is too old for current CMake.
CPMAddPackage(
    NAME backward
    GITHUB_REPOSITORY bombela/backward-cpp
    GIT_TAG v1.6
    DOWNLOAD_ONLY YES
)

set_target_properties(fmt spdlog boost_pfr PROPERTIES SYSTEM TRUE)

add_library(rapidjson INTERFACE)
target_include_directories(rapidjson SYSTEM INTERFACE "${rapidjson_SOURCE_DIR}/include")

add_library(backward INTERFACE)
target_include_directories(backward SYSTEM INTERFACE "${backward_SOURCE_DIR}")
# With libdw, crash traces show file and line numbers instead of bare addresses.
pkg_check_modules(LIBDW IMPORTED_TARGET libdw)
if(LIBDW_FOUND)
    target_compile_definitions(backward INTERFACE BACKWARD_HAS_DW=1)
    target_link_libraries(backward INTERFACE PkgConfig::LIBDW)
else()
    message(STATUS "libdw not found: crash traces will lack file and line numbers")
endif()

add_library(project_options INTERFACE)
target_compile_features(project_options INTERFACE cxx_std_26)
target_compile_definitions(project_options INTERFACE QT_DISABLE_DEPRECATED_UP_TO=0x060A00)
configure_linker(project_options)
enable_sanitizers(project_options)

add_library(project_warnings INTERFACE)
set_project_warnings(project_warnings)

set(PI_HELPER_DIR "${CMAKE_INSTALL_FULL_LIBDIR}/forklift")

# Keep the Settings order independent of the filesystem.
set(PI_THEME_IDS classic midnight graphite aurora nord dracula catppuccin
    catppuccinmacchiato catppuccinfrappe tokyonight solarized gruvbox rosepine everforest)
foreach(id IN LISTS PI_THEME_IDS)
    list(APPEND PI_THEME_FILES "themes/${id}.json")
    configure_file("themes/${id}.json" "forklift-data/themes/${id}.json" COPYONLY)
endforeach()
list(JOIN PI_THEME_IDS " " PI_THEME_ORDER)
set_property(SOURCE src/themecatalog.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    PI_THEME_DIR="${CMAKE_INSTALL_FULL_DATADIR}/forklift/themes"
    PI_THEME_ORDER="${PI_THEME_ORDER}")

# import backend
add_subdirectory(libpi)

##
## PKGBUILD scanner
##
add_library(pi-scan STATIC src/files.hpp src/pkgscan.hpp src/pkgscan.cpp src/gitoutput.hpp src/gitoutput.cpp
    src/recipe.hpp src/recipe.cpp src/filescan.hpp src/filescan.cpp)
target_include_directories(pi-scan PUBLIC src)
target_link_libraries(pi-scan PUBLIC Qt6::Core PRIVATE pi::pi project_options project_warnings)
# the GUI registers Finding, ScriptFile and DiffRun for QML
qt_extract_metatypes(pi-scan)

add_executable(forklift-scan src/scan/main.cpp
    src/aurbuild.hpp src/aurbuild.cpp
    src/sandbox.hpp src/sandbox.cpp
    src/cachefolder.hpp src/cachefolder.cpp)
target_compile_definitions(forklift-scan PRIVATE PI_VERSION="${PROJECT_VERSION}")
target_link_libraries(forklift-scan PRIVATE pi-scan project_options project_warnings backward)

##
## Menu entries and followed projects
##
add_library(pi-appimage STATIC src/appimagedesktop.hpp src/appimagedesktop.cpp
    src/appimagesource.hpp src/appimagesource.cpp
    src/appimageimport.hpp src/appimageimport.cpp
    src/launcher.hpp src/launcher.cpp
    src/binaries.hpp src/binaries.cpp
    src/strays.hpp src/strays.cpp
    src/wrapper.hpp src/wrapper.cpp
    src/clones.hpp src/clones.cpp
    src/gitprojects.hpp src/gitprojects.cpp)
target_include_directories(pi-appimage PUBLIC src)
target_link_libraries(pi-appimage PUBLIC Qt6::Core PRIVATE PkgConfig::LIBARCHIVE project_options project_warnings)

##
## GUI frontend shared code
##
qt_add_library(pi-frontend STATIC
    src/files.hpp src/process.hpp src/qt_utils.hpp src/memory.hpp
    src/alpmdb.hpp src/alpmdb.cpp
    src/neededby.hpp src/neededby.cpp
    src/history.hpp src/history.cpp
    src/catalog.hpp src/catalog.cpp
    src/localapps.hpp src/localapps.cpp
    src/textsearch.hpp src/textsearch.cpp
    src/packagelist.hpp src/packagelist.cpp
    src/packagemodel.hpp src/packagemodel.cpp
    src/packagerelations.hpp src/packagerelations.cpp
    src/firststart.hpp src/firststart.cpp
    src/tagstore.hpp src/tagstore.cpp
    src/aurclient.hpp src/aurclient.cpp
    src/flatpakclient.hpp src/flatpakclient.cpp
    src/appimageclient.hpp src/appimageclient.cpp
    src/gitclient.hpp src/gitclient.cpp
    src/projectrecord.hpp src/projectrecord.cpp
    src/binaryclient.hpp src/binaryclient.cpp
    src/cloneclient.hpp src/cloneclient.cpp
    src/gitrun.hpp src/gitrun.cpp
    src/sourceclient.hpp src/sourceclient.cpp
    src/gitupdates.hpp src/gitupdates.cpp
    src/updatepace.hpp src/updatepace.cpp
    src/pythonrules.hpp src/pythonrules.cpp
    src/pythonimports.hpp src/pythonimports.cpp
    src/pythonpackages.hpp src/pythonpackages.cpp
    src/pythonremoval.hpp src/pythonremoval.cpp
    src/pythonenvironments.hpp src/pythonenvironments.cpp
    src/pythonrequirements.hpp src/pythonrequirements.cpp
    src/pythonchanges.hpp src/pythonchanges.cpp
    src/pythoninstall.hpp src/pythoninstall.cpp
    src/pythonupdates.hpp src/pythonupdates.cpp
    src/pythonchecks.hpp src/pythonchecks.cpp
    src/pythonindex.hpp src/pythonindex.cpp
    src/pythonclient.hpp src/pythonclient.cpp
    src/sandbox.hpp src/sandbox.cpp
    src/filescanner.hpp src/filescanner.cpp
    src/installedscan.hpp src/installedscan.cpp
    src/cachefolder.hpp src/cachefolder.cpp
    src/assetdownload.hpp src/assetdownload.cpp
    src/releasechecker.hpp src/releasechecker.cpp
    src/originaldata.hpp src/originaldata.cpp
    src/packagekind.hpp src/packagekind.cpp
    src/projectpictures.hpp src/projectpictures.cpp
    src/screenshots.hpp src/screenshots.cpp
    src/projectnotes.hpp src/projectnotes.cpp
    src/iconprovider.hpp src/iconprovider.cpp
    src/icontheme.hpp src/icontheme.cpp
    src/graphics.hpp src/graphics.cpp
    src/frameeffects.hpp src/frameeffects.cpp
    src/decorationhost.hpp src/systemtitlebar.hpp src/systemtitlebar.cpp
    src/kwinconfig.hpp src/kwinconfig.cpp
    src/transaction.hpp src/transaction.cpp
    src/updatenotice.hpp src/updatenotice.cpp
    src/wheelscroll.hpp src/wheelscroll.cpp
    src/themecatalog.hpp src/themecatalog.cpp
    src/pendingchanges.hpp src/backend.hpp src/backend.cpp
    src/terminal/arguments.hpp src/terminal/arguments.cpp
    src/terminal/console.hpp src/terminal/console.cpp
    src/terminal/picklist.hpp src/terminal/picklist.cpp
    src/terminal/menu.cpp
    src/terminal/session.hpp src/terminal/session.cpp)

# Set to the version by the release workflow: such a copy offers its own newer releases.
# One from a package repository or the AUR leaves that to pacman and the AUR.
set(FORKLIFT_RELEASE "" CACHE STRING "Version of the GitHub release this is built as")
target_compile_definitions(pi-frontend
    PUBLIC PI_VERSION="${PROJECT_VERSION}"
    PRIVATE FORKLIFT_RELEASE="${FORKLIFT_RELEASE}" PI_MODULE_DIR="${PI_HELPER_DIR}")
target_include_directories(pi-frontend PUBLIC src)
target_link_libraries(pi-frontend
    PUBLIC project_options project_warnings pi::pi pi-scan pi-appimage
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Network
    PRIVATE Qt6::Concurrent Qt6::Widgets AppStreamQt ryml::ryml Boost::pfr)
qt_add_resources(pi-frontend classic_theme PREFIX "/" FILES themes/classic.json)

# Put all QML files at the module root so implicit imports see Look as a singleton.
file(GLOB PI_QML_FILES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "qml/*.qml")
foreach(file IN LISTS PI_QML_FILES)
    get_filename_component(name "${file}" NAME)
    set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
# must precede qt_add_qml_module
set_source_files_properties(qml/Look.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

set(QT_QML_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
qt_add_qml_module(pi-frontend
    URI CachyOS.PackageInstaller
    VERSION 1.0
    PLUGIN_TARGET pi-frontend-plugin
    DEPENDENCIES QtQuick
    QML_FILES ${PI_QML_FILES}
    RESOURCES
        pkglist.yaml
        icons/forklift.png
        icons/cachyos-pi.png
        icons/cachyos-kernel.png
        icons/cachyos-logo.png)

qt_add_executable(${PROJECT_NAME} src/main.cpp src/helperpath.cpp)
target_compile_definitions(${PROJECT_NAME} PRIVATE
    PI_HELPER_PATH="${PI_HELPER_DIR}/forklift-helper"
    PI_SCAN_PATH="${CMAKE_INSTALL_FULL_BINDIR}/forklift-scan")
target_link_libraries(${PROJECT_NAME} PRIVATE
    pi-frontend-plugin pi-frontend Qt6::Widgets Qt6::QuickControls2 backward)

# glob over all translations in the folder
file(GLOB PI_TS_FILES CONFIGURE_DEPENDS i18n/forklift_*.ts)
list(REMOVE_ITEM PI_TS_FILES ${CMAKE_CURRENT_SOURCE_DIR}/i18n/forklift_en.ts)
# lupdate cannot discover the IDs constructed by Look.themeText().
qt_add_translations(TARGETS ${PROJECT_NAME} SOURCE_TARGETS ${PROJECT_NAME} pi-frontend pi-scan
    SOURCES i18n/theme-ids.ts
    TS_FILES ${PI_TS_FILES} PLURALS_TS_FILE i18n/forklift_en.ts)

# What the title bar asks of the window manager. Each part needs a library of its own and is
# left out without it; the window works all the same.
pkg_check_modules(WAYLAND_CLIENT IMPORTED_TARGET wayland-client)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner)
find_package(Qt6 6.10 QUIET OPTIONAL_COMPONENTS GuiPrivate)
if(WAYLAND_CLIENT_FOUND AND WAYLAND_PROTOCOLS_DIR AND WAYLAND_SCANNER AND TARGET Qt6::GuiPrivate)
    # The header is enough: the one request used is an inline function in it.
    set(xdg_shell_xml "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
    set(xdg_shell_header "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell/xdg-shell-client-protocol.h")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell")
    add_custom_command(OUTPUT "${xdg_shell_header}"
        COMMAND "${WAYLAND_SCANNER}" client-header "${xdg_shell_xml}" "${xdg_shell_header}"
        DEPENDS "${xdg_shell_xml}")
    target_sources(pi-frontend PRIVATE "${xdg_shell_header}")
    target_include_directories(pi-frontend SYSTEM PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell")
    target_link_libraries(pi-frontend PRIVATE PkgConfig::WAYLAND_CLIENT Qt6::GuiPrivate)
    target_compile_definitions(pi-frontend PRIVATE PI_WINDOW_MENU_WAYLAND)
else()
    message(STATUS "wayland-client, wayland-protocols or Qt's private headers not found: no window menu on Wayland")
endif()
find_package(X11 QUIET)
if(X11_FOUND)
    target_link_libraries(pi-frontend PRIVATE X11::X11)
    target_compile_definitions(pi-frontend PRIVATE PI_WINDOW_MENU_X11)
else()
    message(STATUS "libX11 not found: no window menu on X11")
endif()
find_package(KF6WindowSystem QUIET)
if(KF6WindowSystem_FOUND)
    target_link_libraries(pi-frontend PRIVATE KF6::WindowSystem)
    target_compile_definitions(pi-frontend PRIVATE PI_WINDOW_SHADOW)
else()
    message(STATUS "KF6WindowSystem not found: no window shadow")
endif()

# Draws the title bar with the decoration chosen in Plasma, if the user wants that. Loaded at run time, because
# the interface it needs is tied to the version of Plasma: after an update that breaks it, the
# app goes on with buttons of its own.
find_package(KDecoration3 QUIET)
find_package(KF6CoreAddons QUIET)
if(TARGET KDecoration3::KDecoration3Private AND TARGET KF6::CoreAddons)
    add_library(forklift-kdecoration MODULE src/kdecoration/host.cpp src/decorationhost.hpp)
    set_target_properties(forklift-kdecoration PROPERTIES PREFIX "")
    target_include_directories(forklift-kdecoration PRIVATE src)
    target_link_libraries(forklift-kdecoration PRIVATE project_options Qt6::Widgets
        KDecoration3::KDecoration KDecoration3::KDecoration3Private KF6::CoreAddons)
    install(TARGETS forklift-kdecoration LIBRARY DESTINATION ${PI_HELPER_DIR})
else()
    message(STATUS "KDecoration3 or KF6CoreAddons not found: the title bar cannot look like that of Plasma")
endif()

# The project warnings are for our own sources, not for the code qmlcachegen generates.
get_target_property(pi_sources pi-frontend SOURCES)
list(FILTER pi_sources INCLUDE REGEX "/\\.rcc/qmlcache/")
set_source_files_properties(${pi_sources} TARGET_DIRECTORY pi-frontend PROPERTIES COMPILE_OPTIONS "-w")

# Neither the privileged helper nor its test variant uses Qt.
function(add_pi_helper target)
    add_executable(${target}
        "${PROJECT_SOURCE_DIR}/src/helper/main.cpp"
        "${PROJECT_SOURCE_DIR}/src/helper/shared.hpp")
    set_target_properties(${target} PROPERTIES AUTOMOC OFF AUTOUIC OFF)
    target_link_libraries(${target} PRIVATE pi::pi project_options project_warnings)
endfunction()

##
## Privileged helper: the only thing that runs as root (through pkexec).
##
add_pi_helper(forklift-helper)
target_link_options(forklift-helper PRIVATE LINKER:--as-needed)

##
## Install
##
configure_file(io.github.dusky-dev.forklift.policy.in io.github.dusky-dev.forklift.policy @ONLY)

install(TARGETS ${PROJECT_NAME} forklift-scan RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS forklift-helper RUNTIME DESTINATION ${PI_HELPER_DIR})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/io.github.dusky-dev.forklift.policy"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)
install(FILES forklift.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES io.github.dusky_dev.forklift.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES icons/forklift.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
install(FILES ${PI_THEME_FILES} DESTINATION ${CMAKE_INSTALL_DATADIR}/forklift/themes)

##
## Tests
##
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
