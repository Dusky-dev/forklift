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

function(add_theme_catalog target)
    target_sources(${target} PRIVATE src/themecatalog.hpp src/themecatalog.cpp)
    target_link_libraries(${target} PRIVATE Boost::pfr)
    qt_add_resources(${target} classic_theme PREFIX "/" FILES themes/classic.json)
endfunction()

# import backend
if(BUILD_TESTING)
    include(CTest)
endif()
add_subdirectory(libpi)

##
## PKGBUILD scanner: text analysis only, shared by the GUI, the CLI and the tests.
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
## Menu entries and followed projects, shared by the GUI and the tests.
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
## GUI
##
qt_add_executable(${PROJECT_NAME}
    src/main.cpp src/files.hpp src/process.hpp src/qt_utils.hpp src/memory.hpp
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
    src/pendingchanges.hpp src/backend.hpp src/backend.cpp
    src/terminal/arguments.hpp src/terminal/arguments.cpp
    src/terminal/console.hpp src/terminal/console.cpp
    src/terminal/picklist.hpp src/terminal/picklist.cpp
    src/terminal/menu.cpp
    src/terminal/session.hpp src/terminal/session.cpp)

add_theme_catalog(${PROJECT_NAME})

set(PI_QML_FILES
    qml/Main.qml
    qml/Look.qml
    qml/WindowFrame.qml
    qml/TitleBarButton.qml
    qml/AppearanceSettings.qml
    qml/Glyph.qml
    qml/AppIcon.qml
    qml/TagMark.qml
    qml/AppCard.qml
    qml/PackageRow.qml
    qml/PillButton.qml
    qml/SourceBadge.qml
    qml/NavButton.qml
    qml/SearchField.qml
    qml/HomePage.qml
    qml/BrowsePage.qml
    qml/PageHeader.qml
    qml/PageList.qml
    qml/UpdatesBanner.qml
    qml/EmptyState.qml
    qml/DetailsPage.qml
    qml/BannerGradient.qml
    qml/ThemePreview.qml
    qml/DetailsHero.qml
    qml/ScreenshotStrip.qml qml/Screenshots.qml
    qml/FactsCard.qml
    qml/PackageFiles.qml
    qml/UpdatesPage.qml
    qml/UpdateNoticeBox.qml
    qml/AurPage.qml
    qml/AurRow.qml
    qml/AurDetailsPage.qml
    qml/FlatpakPage.qml
    qml/FlatpakDetailsPage.qml
    qml/AppImagePage.qml
    qml/AppImageRow.qml
    qml/AppImageStatus.qml
    qml/AppImageOptionsDialog.qml
    qml/AppImageRemoveDialog.qml
    qml/FuseNotice.qml
    qml/ProjectDialog.qml
    qml/GitPage.qml
    qml/WhatsNewDialog.qml
    qml/GitPackagePage.qml
    qml/GitRecipePage.qml
    qml/ProgramRow.qml
    qml/ProgramDialog.qml
    qml/ProgramRemoveDialog.qml
    qml/CloneRow.qml
    qml/CloneStatus.qml
    qml/CloneDialog.qml
    qml/CloneRemoveDialog.qml
    qml/PythonPage.qml
    qml/PythonRow.qml
    qml/PythonDetailsPage.qml
    qml/PythonInstallDialog.qml
    qml/PythonFoldersDialog.qml
    qml/PythonPartRow.qml
    qml/PythonEnvironmentsPage.qml
    qml/PythonEnvironmentPage.qml
    qml/PythonTrashDialog.qml
    qml/ReviewCheckBox.qml
    qml/FindingList.qml
    qml/ScanNotice.qml
    qml/MalwareNotices.qml
    qml/VirusTotalLink.qml
    qml/SecondCopyNotice.qml
    qml/Toggle.qml
    qml/InfoItem.qml
    qml/WebLink.qml
    qml/SettingsAppearance.qml
    qml/WelcomePage.qml
    qml/WelcomeTags.qml
    qml/SettingsMirrors.qml
    qml/SettingsPage.qml
    qml/SettingsSafety.qml
    qml/SettingsSection.qml
    qml/SettingsSources.qml
    qml/SettingsTags.qml
    qml/CodeView.qml
    qml/PlainText.qml
    qml/CopyText.qml
    qml/CopyLine.qml
    qml/CopyProse.qml
    qml/LogView.qml
    qml/Heading.qml
    qml/SectionTitle.qml
    qml/Muted.qml
    qml/Notice.qml
    qml/ScrollPage.qml
    qml/Card.qml
    qml/Pill.qml
    qml/Chip.qml
    qml/Choice.qml
    qml/Dialog.qml
    qml/Sheet.qml
    qml/OptionRow.qml
    qml/CappedList.qml
    qml/TransactionDialog.qml
    qml/TransactionBar.qml
    qml/RunningLine.qml
    qml/AurReviewDialog.qml
    qml/ActionBar.qml
    qml/PendingBar.qml
    qml/PendingPage.qml
    qml/HistoryPage.qml
    qml/HistoryRunPage.qml
    qml/HistoryCard.qml
    qml/QueueButton.qml
    qml/SortBox.qml
    qml/SelectToggle.qml
    qml/FilterBox.qml
    qml/TagPill.qml
    qml/TagDialog.qml
    qml/UpdatePaceButton.qml
    qml/UpdatePaceDialog.qml
    qml/UpdatePaceField.qml
    qml/TagEditor.qml
    qml/TextInputField.qml
    qml/TextMenu.qml
    qml/ToggleCard.qml
    qml/SettingCard.qml
)
# Serve the QML files from the module root. Left in qml/, each file would also see its
# siblings through the implicit directory import, which knows nothing about the qmldir
# (and so would treat the Look singleton as a plain type).
foreach(file IN LISTS PI_QML_FILES)
    get_filename_component(name "${file}" NAME)
    set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
# must precede qt_add_qml_module
set_source_files_properties(qml/Look.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(${PROJECT_NAME}
    URI CachyOS.PackageInstaller
    VERSION 1.0
    QML_FILES ${PI_QML_FILES}
    RESOURCES
        pkglist.yaml
        icons/forklift.png
        icons/cachyos-pi.png
        icons/cachyos-kernel.png
        icons/cachyos-logo.png)

# glob over all translations in the folder
file(GLOB PI_TS_FILES CONFIGURE_DEPENDS i18n/forklift_*.ts)
list(REMOVE_ITEM PI_TS_FILES ${CMAKE_CURRENT_SOURCE_DIR}/i18n/forklift_en.ts)
# lupdate cannot discover the IDs constructed by Look.themeText().
qt_add_translations(TARGETS ${PROJECT_NAME} SOURCE_TARGETS ${PROJECT_NAME} pi-scan
    SOURCES i18n/theme-ids.ts
    TS_FILES ${PI_TS_FILES} PLURALS_TS_FILE i18n/forklift_en.ts)

# Set to the version by the release workflow: such a copy offers its own newer releases.
# One from a package repository or the AUR leaves that to pacman and the AUR.
set(FORKLIFT_RELEASE "" CACHE STRING "Version of the GitHub release this is built as")
target_compile_definitions(${PROJECT_NAME} PRIVATE
    FORKLIFT_RELEASE="${FORKLIFT_RELEASE}"
    PI_VERSION="${PROJECT_VERSION}"
    PI_MODULE_DIR="${PI_HELPER_DIR}"
    PI_HELPER_PATH="${PI_HELPER_DIR}/forklift-helper"
    PI_SCAN_PATH="${CMAKE_INSTALL_FULL_BINDIR}/forklift-scan")
target_include_directories(${PROJECT_NAME} PRIVATE src)
target_link_libraries(${PROJECT_NAME} PRIVATE
    project_options project_warnings pi::pi pi-scan pi-appimage
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Concurrent
    AppStreamQt PkgConfig::LIBALPM ryml::ryml backward)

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
    target_sources(${PROJECT_NAME} PRIVATE "${xdg_shell_header}")
    target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell")
    target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::WAYLAND_CLIENT Qt6::GuiPrivate)
    target_compile_definitions(${PROJECT_NAME} PRIVATE PI_WINDOW_MENU_WAYLAND)
else()
    message(STATUS "wayland-client, wayland-protocols or Qt's private headers not found: no window menu on Wayland")
endif()
find_package(X11 QUIET)
if(X11_FOUND)
    target_link_libraries(${PROJECT_NAME} PRIVATE X11::X11)
    target_compile_definitions(${PROJECT_NAME} PRIVATE PI_WINDOW_MENU_X11)
else()
    message(STATUS "libX11 not found: no window menu on X11")
endif()
find_package(KF6WindowSystem QUIET)
if(KF6WindowSystem_FOUND)
    target_link_libraries(${PROJECT_NAME} PRIVATE KF6::WindowSystem)
    target_compile_definitions(${PROJECT_NAME} PRIVATE PI_WINDOW_SHADOW)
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
get_target_property(pi_sources ${PROJECT_NAME} SOURCES)
list(FILTER pi_sources INCLUDE REGEX "/\\.rcc/qmlcache/")
set_source_files_properties(${pi_sources} TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES COMPILE_OPTIONS "-w")

##
## Privileged helper: the only thing that runs as root (through pkexec).
##
add_executable(forklift-helper src/helper/main.cpp src/helper/shared.hpp)
target_link_options(forklift-helper PRIVATE LINKER:--as-needed)
target_link_libraries(forklift-helper PRIVATE pi::pi project_options project_warnings)

##
## Install
##
configure_file(io.github.dusky-dev.forklift.policy.in io.github.dusky-dev.forklift.policy @ONLY)

install(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS forklift-scan RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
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
    find_package(Qt6 6.10 REQUIRED COMPONENTS Test)
    qt_add_executable(test-pkgscan tests/test_pkgscan.cpp)
    target_compile_definitions(test-pkgscan PRIVATE TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    target_link_libraries(test-pkgscan PRIVATE pi-scan project_options Qt6::Test)
    add_test(NAME pkgscan COMMAND test-pkgscan)

    qt_add_executable(test-filescan tests/test_filescan.cpp)
    target_link_libraries(test-filescan PRIVATE pi-scan project_options Qt6::Test)
    # it installs the build into a folder of its own and reads every file of it
    target_compile_definitions(test-filescan PRIVATE BUILD_DIR="${CMAKE_BINARY_DIR}" CMAKE_PROGRAM="${CMAKE_COMMAND}")
    add_test(NAME filescan COMMAND test-filescan)

    qt_add_executable(test-installedscan tests/test_installedscan.cpp src/installedscan.hpp src/installedscan.cpp)
    target_include_directories(test-installedscan PRIVATE src)
    target_link_libraries(test-installedscan PRIVATE pi-scan pi::pi project_options project_warnings Qt6::Test Qt6::Qml Qt6::Concurrent)
    add_test(NAME installedscan COMMAND test-installedscan)

    qt_add_executable(test-gitoutput tests/test_gitoutput.cpp)
    target_link_libraries(test-gitoutput PRIVATE pi-scan project_options Qt6::Test)
    add_test(NAME gitoutput COMMAND test-gitoutput)

    qt_add_executable(test-aurbuild tests/test_aurbuild.cpp src/aurbuild.hpp
        src/sandbox.hpp src/sandbox.cpp)
    target_compile_definitions(test-aurbuild PRIVATE SCAN="$<TARGET_FILE:forklift-scan>")
    target_link_libraries(test-aurbuild PRIVATE pi-scan project_options project_warnings Qt6::Test)
    add_dependencies(test-aurbuild forklift-scan)
    add_test(NAME aurbuild COMMAND test-aurbuild)

    qt_add_executable(test-recipe tests/test_recipe.cpp
        src/sandbox.hpp src/sandbox.cpp
        src/cachefolder.hpp src/cachefolder.cpp
        src/gitrun.hpp src/gitrun.cpp)
    target_link_libraries(test-recipe PRIVATE pi-scan pi::pi project_options project_warnings Qt6::Test)
    add_test(NAME recipe COMMAND test-recipe)

    qt_add_executable(test-pkglist tests/test_pkglist.cpp
        src/alpmdb.hpp src/alpmdb.cpp
        src/neededby.hpp src/neededby.cpp
        src/textsearch.hpp src/textsearch.cpp
        src/packagelist.hpp src/packagelist.cpp
        src/localapps.hpp src/localapps.cpp
        src/catalog.hpp src/catalog.cpp)
    target_compile_definitions(test-pkglist PRIVATE PKGLIST_FILE="${CMAKE_CURRENT_SOURCE_DIR}/pkglist.yaml")
    target_include_directories(test-pkglist PRIVATE src)
    target_link_libraries(test-pkglist PRIVATE project_options project_warnings pi::pi pi-appimage
        Qt6::Test Qt6::Qml AppStreamQt PkgConfig::LIBALPM ryml::ryml)
    add_test(NAME pkglist COMMAND test-pkglist)

    qt_add_executable(test-localapps tests/test_localapps.cpp
        src/alpmdb.hpp src/alpmdb.cpp
        src/neededby.hpp src/neededby.cpp
        src/textsearch.hpp src/textsearch.cpp
        src/packagelist.hpp src/packagelist.cpp
        src/localapps.hpp src/localapps.cpp
        src/catalog.hpp src/catalog.cpp)
    target_include_directories(test-localapps PRIVATE src)
    target_link_libraries(test-localapps PRIVATE project_options project_warnings pi::pi pi-appimage
        Qt6::Test Qt6::Qml AppStreamQt PkgConfig::LIBALPM ryml::ryml)
    add_test(NAME localapps COMMAND test-localapps)

    qt_add_executable(test-screenshots tests/test_screenshots.cpp
        src/screenshots.hpp src/screenshots.cpp
        src/alpmdb.hpp src/alpmdb.cpp
        src/neededby.hpp src/neededby.cpp
        src/textsearch.hpp src/textsearch.cpp
        src/packagelist.hpp src/packagelist.cpp
        src/localapps.hpp src/localapps.cpp
        src/catalog.hpp src/catalog.cpp)
    target_include_directories(test-screenshots PRIVATE src)
    target_link_libraries(test-screenshots PRIVATE project_options project_warnings pi::pi pi-appimage
        Qt6::Test Qt6::Qml Qt6::Network Qt6::Concurrent AppStreamQt PkgConfig::LIBALPM ryml::ryml)
    target_compile_definitions(test-screenshots PRIVATE PI_VERSION="test")
    add_test(NAME screenshots COMMAND test-screenshots)

    qt_add_executable(test-packagemodel tests/test_packagemodel.cpp
        src/alpmdb.hpp src/alpmdb.cpp
        src/neededby.hpp src/neededby.cpp
        src/textsearch.hpp src/textsearch.cpp
        src/packagelist.hpp src/packagelist.cpp
        src/packagemodel.hpp src/packagemodel.cpp
        src/tagstore.hpp src/tagstore.cpp)
    target_include_directories(test-packagemodel PRIVATE src)
    target_link_libraries(test-packagemodel PRIVATE project_options project_warnings pi::pi
        Qt6::Test Qt6::Qml PkgConfig::LIBALPM)
    add_test(NAME packagemodel COMMAND test-packagemodel)

    qt_add_executable(test-packagefilter tests/test_packagefilter.cpp
        src/alpmdb.hpp src/alpmdb.cpp
        src/neededby.hpp src/neededby.cpp
        src/textsearch.hpp src/textsearch.cpp
        src/packagelist.hpp src/packagelist.cpp
        src/packagemodel.hpp src/packagemodel.cpp
        src/tagstore.hpp src/tagstore.cpp)
    target_include_directories(test-packagefilter PRIVATE src)
    target_link_libraries(test-packagefilter PRIVATE project_options project_warnings pi::pi
        Qt6::Test Qt6::Qml PkgConfig::LIBALPM)
    add_test(NAME packagefilter COMMAND test-packagefilter)

    qt_add_executable(test-firststart tests/test_firststart.cpp src/firststart.hpp src/firststart.cpp)
    target_include_directories(test-firststart PRIVATE src)
    target_link_libraries(test-firststart PRIVATE project_options project_warnings Qt6::Test)
    add_test(NAME firststart COMMAND test-firststart)

    qt_add_executable(test-neededby tests/test_neededby.cpp src/neededby.hpp src/neededby.cpp)
    target_include_directories(test-neededby PRIVATE src)
    target_link_libraries(test-neededby PRIVATE project_options project_warnings Qt6::Test)
    add_test(NAME neededby COMMAND test-neededby)

    qt_add_executable(test-history tests/test_history.cpp src/history.hpp src/history.cpp src/textsearch.hpp src/textsearch.cpp)
    target_include_directories(test-history PRIVATE src)
    target_link_libraries(test-history PRIVATE project_options project_warnings Qt6::Test Qt6::Qml)
    add_test(NAME history COMMAND test-history)

    qt_add_executable(test-arguments tests/test_arguments.cpp src/terminal/arguments.hpp src/terminal/arguments.cpp)
    target_include_directories(test-arguments PRIVATE src)
    target_link_libraries(test-arguments PRIVATE project_options project_warnings Qt6::Test)
    add_test(NAME arguments COMMAND test-arguments)

    qt_add_executable(test-picklist tests/test_picklist.cpp src/terminal/arguments.hpp src/terminal/arguments.cpp
        src/terminal/console.hpp src/terminal/console.cpp src/terminal/picklist.hpp src/terminal/picklist.cpp)
    target_include_directories(test-picklist PRIVATE src)
    target_link_libraries(test-picklist PRIVATE project_options project_warnings Qt6::Test)
    add_test(NAME picklist COMMAND test-picklist)

    qt_add_executable(test-tagstore tests/test_tagstore.cpp src/tagstore.hpp src/tagstore.cpp)
    target_include_directories(test-tagstore PRIVATE src)
    target_link_libraries(test-tagstore PRIVATE project_options project_warnings Qt6::Test Qt6::Qml)
    add_test(NAME tagstore COMMAND test-tagstore)

    qt_add_executable(test-updatepace tests/test_updatepace.cpp src/updatepace.hpp src/updatepace.cpp)
    target_include_directories(test-updatepace PRIVATE src)
    target_link_libraries(test-updatepace PRIVATE project_options project_warnings Qt6::Test Qt6::Qml)
    add_test(NAME updatepace COMMAND test-updatepace)

    qt_add_executable(test-originaldata tests/test_originaldata.cpp src/originaldata.hpp src/originaldata.cpp)
    target_include_directories(test-originaldata PRIVATE src)
    target_link_libraries(test-originaldata PRIVATE project_options project_warnings Qt6::Test)
    add_test(NAME originaldata COMMAND test-originaldata)

    add_executable(forklift-helper-test src/helper/main.cpp)
    target_compile_definitions(forklift-helper-test PRIVATE PI_HELPER_TESTING)
    target_link_libraries(forklift-helper-test PRIVATE pi::pi project_options project_warnings)

    qt_add_executable(test-helper tests/test_helper.cpp)
    target_compile_definitions(test-helper PRIVATE
        TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
        HELPER="$<TARGET_FILE:forklift-helper-test>")
    target_link_libraries(test-helper PRIVATE project_options Qt6::Test)
    add_dependencies(test-helper forklift-helper-test)
    add_test(NAME helper COMMAND test-helper)

    qt_add_executable(test-transaction tests/test_transaction.cpp src/transaction.cpp src/transaction.hpp
        src/pythonremoval.hpp src/pythonremoval.cpp src/pythonimports.hpp src/pythonimports.cpp src/pythonpackages.hpp src/pythonpackages.cpp src/pythonrules.hpp src/pythonrules.cpp
        src/sandbox.hpp src/sandbox.cpp $<TARGET_OBJECTS:pi_doctest_main>)
    target_compile_definitions(test-transaction PRIVATE PI_HELPER_PATH="/missing" PI_SCAN_PATH="/missing" DOCTEST_CONFIG_SUPER_FAST_ASSERTS)
    target_include_directories(test-transaction PRIVATE src libpi/tests)
    target_link_libraries(test-transaction PRIVATE pi::pi pi-scan project_options project_warnings doctest::doctest Qt6::Test Qt6::Qml Qt6::Gui Qt6::Concurrent)
    add_dependencies(test-transaction forklift-scan)
    add_test(NAME transaction COMMAND test-transaction)
    set_tests_properties(transaction PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

    qt_add_executable(test-appimage tests/test_appimage.cpp)
    target_link_libraries(test-appimage PRIVATE pi-appimage project_options Qt6::Test)
    add_test(NAME appimage COMMAND test-appimage)

    qt_add_executable(test-launcher tests/test_launcher.cpp)
    target_link_libraries(test-launcher PRIVATE pi-appimage project_options Qt6::Test)
    add_test(NAME launcher COMMAND test-launcher)

    qt_add_executable(test-gitprojects tests/test_gitprojects.cpp)
    target_link_libraries(test-gitprojects PRIVATE pi-appimage project_options Qt6::Test)
    add_test(NAME gitprojects COMMAND test-gitprojects)

    qt_add_executable(test-projectnotes tests/test_projectnotes.cpp
        src/projectnotes.hpp src/projectnotes.cpp)
    target_include_directories(test-projectnotes PRIVATE src)
    target_compile_definitions(test-projectnotes PRIVATE PI_VERSION="${PROJECT_VERSION}")
    target_link_libraries(test-projectnotes PRIVATE pi-appimage project_options project_warnings Qt6::Test Qt6::Gui Qt6::Qml Qt6::Network)
    add_test(NAME projectnotes COMMAND test-projectnotes)
    set_tests_properties(projectnotes PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

    qt_add_executable(test-binaries tests/test_binaries.cpp)
    target_link_libraries(test-binaries PRIVATE pi-appimage project_options Qt6::Test PkgConfig::LIBARCHIVE)
    add_test(NAME binaries COMMAND test-binaries)

    qt_add_executable(test-clones tests/test_clones.cpp
        src/cloneclient.hpp src/cloneclient.cpp
        src/history.hpp src/history.cpp
        src/textsearch.hpp src/textsearch.cpp
        src/projectrecord.hpp src/projectrecord.cpp)
    target_include_directories(test-clones PRIVATE src)
    target_link_libraries(test-clones PRIVATE pi-appimage pi::pi project_options project_warnings Qt6::Test Qt6::Qml)
    add_test(NAME clones COMMAND test-clones)

    qt_add_executable(test-gitupdates tests/test_gitupdates.cpp
        src/gitupdates.hpp src/gitupdates.cpp
        src/history.hpp src/history.cpp
        src/appimageclient.hpp src/appimageclient.cpp
        src/binaryclient.hpp src/binaryclient.cpp
        src/cloneclient.hpp src/cloneclient.cpp
        src/gitclient.hpp src/gitclient.cpp
        src/sourceclient.hpp src/sourceclient.cpp
        src/projectrecord.hpp src/projectrecord.cpp
        src/releasechecker.hpp src/releasechecker.cpp
        src/assetdownload.hpp src/assetdownload.cpp
        src/filescanner.hpp src/filescanner.cpp
        src/cachefolder.hpp src/cachefolder.cpp
        src/gitrun.hpp src/gitrun.cpp
        src/sandbox.hpp src/sandbox.cpp
        src/textsearch.hpp src/textsearch.cpp
        src/packagelist.hpp src/packagelist.cpp
        src/alpmdb.hpp src/alpmdb.cpp
        src/neededby.hpp src/neededby.cpp
        src/catalog.hpp src/catalog.cpp
        src/localapps.hpp src/localapps.cpp
        src/icontheme.hpp src/icontheme.cpp
        src/pythonpackages.hpp src/pythonpackages.cpp
        src/pythonrules.hpp src/pythonrules.cpp)
    target_include_directories(test-gitupdates PRIVATE src)
    target_compile_definitions(test-gitupdates PRIVATE PI_VERSION="${PROJECT_VERSION}" PI_SCAN_PATH="/missing" PI_HELPER_PATH="/missing")
    target_link_libraries(test-gitupdates PRIVATE pi-appimage pi-scan pi::pi project_options project_warnings
        Qt6::Test Qt6::Gui Qt6::Qml Qt6::Network Qt6::Concurrent AppStreamQt PkgConfig::LIBALPM PkgConfig::LIBARCHIVE ryml::ryml)
    add_test(NAME gitupdates COMMAND test-gitupdates)
    # both write the record of the projects
    set_tests_properties(clones gitupdates PROPERTIES RESOURCE_LOCK project-record)

    qt_add_executable(test-python tests/test_python.cpp
        src/pythonrules.hpp src/pythonrules.cpp
        src/pythonimports.hpp src/pythonimports.cpp
        src/pythonpackages.hpp src/pythonpackages.cpp
        src/pythonremoval.hpp src/pythonremoval.cpp
        src/pythonenvironments.hpp src/pythonenvironments.cpp
        src/pythonrequirements.hpp src/pythonrequirements.cpp
        src/pythonchanges.hpp src/pythonchanges.cpp
        src/pythonchecks.hpp src/pythonchecks.cpp
        src/pythoninstall.hpp src/pythoninstall.cpp
        src/pythonindex.hpp src/pythonindex.cpp)
    target_include_directories(test-python PRIVATE src)
    target_compile_definitions(test-python PRIVATE PI_VERSION="${PROJECT_VERSION}")
    target_link_libraries(test-python PRIVATE pi::pi project_options project_warnings Qt6::Test Qt6::Qml Qt6::Network Qt6::Concurrent)
    add_test(NAME python COMMAND test-python)

    qt_add_executable(test-themecatalog tests/test_themecatalog.cpp)
    add_theme_catalog(test-themecatalog)
    qt_query_qml_module(${PROJECT_NAME} QMLDIR pi_qmldir MODULE_RESOURCE_PATH pi_qml_path)
    qt_add_resources(test-themecatalog theme_qml PREFIX "${pi_qml_path}"
        FILES "${pi_qmldir}" qml/Look.qml qml/AppearanceSettings.qml qml/Card.qml)
    target_include_directories(test-themecatalog PRIVATE src)
    target_link_libraries(test-themecatalog PRIVATE project_options project_warnings pi::pi Qt6::Test Qt6::Qml Qt6::Quick)
    add_test(NAME themecatalog COMMAND test-themecatalog)
    set_tests_properties(themecatalog PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

    qt_add_executable(test-windowframe tests/test_windowframe.cpp src/frameeffects.hpp src/frameeffects.cpp
        src/decorationhost.hpp src/systemtitlebar.hpp src/systemtitlebar.cpp
        src/kwinconfig.hpp src/kwinconfig.cpp)
    target_compile_definitions(test-windowframe PRIVATE PI_MODULE_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    if(TARGET forklift-kdecoration)
        add_dependencies(test-windowframe forklift-kdecoration)
    endif()
    add_theme_catalog(test-windowframe)
    qt_add_resources(test-windowframe frame_qml PREFIX "${pi_qml_path}"
        FILES "${pi_qmldir}" qml/Look.qml qml/AppearanceSettings.qml qml/WindowFrame.qml qml/TitleBarButton.qml
              qml/Glyph.qml qml/PlainText.qml qml/Dialog.qml)
    target_include_directories(test-windowframe PRIVATE src)
    target_link_libraries(test-windowframe PRIVATE project_options project_warnings pi::pi Qt6::Test Qt6::Qml Qt6::Quick)
    add_test(NAME windowframe COMMAND test-windowframe)
    set_tests_properties(windowframe PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

    qt_add_executable(test-copytext tests/test_copytext.cpp)
    add_theme_catalog(test-copytext)
    qt_add_resources(test-copytext copy_qml PREFIX "${pi_qml_path}"
        FILES "${pi_qmldir}" qml/Look.qml qml/AppearanceSettings.qml qml/PlainText.qml qml/TextMenu.qml
              qml/CopyText.qml qml/CopyLine.qml qml/CopyProse.qml)
    target_include_directories(test-copytext PRIVATE src)
    target_link_libraries(test-copytext PRIVATE project_options project_warnings pi::pi Qt6::Test Qt6::Qml Qt6::Quick)
    add_test(NAME copytext COMMAND test-copytext)
    set_tests_properties(copytext PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

    qt_add_executable(test-iconhints tests/test_iconhints.cpp
        src/packagekind.hpp src/packagekind.cpp
        src/projectpictures.hpp src/projectpictures.cpp)
    target_compile_definitions(test-iconhints PRIVATE PI_VERSION="${PROJECT_VERSION}")
    target_link_libraries(test-iconhints PRIVATE pi-appimage project_options project_warnings Qt6::Test Qt6::Gui Qt6::Network)
    add_test(NAME iconhints COMMAND test-iconhints)

    qt_add_executable(test-icontheme tests/test_icontheme.cpp src/icontheme.hpp src/icontheme.cpp)
    target_include_directories(test-icontheme PRIVATE src)
    target_link_libraries(test-icontheme PRIVATE project_options project_warnings Qt6::Test)
    add_test(NAME icontheme COMMAND test-icontheme)

    qt_add_executable(test-wheelscroll tests/test_wheelscroll.cpp src/wheelscroll.hpp src/wheelscroll.cpp)
    target_include_directories(test-wheelscroll PRIVATE src)
    target_link_libraries(test-wheelscroll PRIVATE project_options project_warnings Qt6::Test Qt6::Qml Qt6::Quick)
    add_test(NAME wheelscroll COMMAND test-wheelscroll)
    set_tests_properties(wheelscroll PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endif()
