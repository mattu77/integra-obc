cmake_minimum_required(VERSION 3.24)

project(IntegraBC
    VERSION 0.1.18
    DESCRIPTION "Integra OBC: scene editor, renderer and asset database for broadcast graphics"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(OBC_BUILD_TESTS "Build unit tests" ON)
option(OBC_BUILD_TOOLS "Build obcctl / obchost tools" ON)
# Engine-recorded data (scene templates, the plugin catalogue, the default environment):
# kept outside the public tree. Without it the programs use OBC's own data (docs/provenance.md, "Engine data").
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/native/tpl_v4.vdb")
    set(_obc_engine_data_default ON)
else()
    set(_obc_engine_data_default OFF)
endif()
option(OBC_ENGINE_DATA "Compile in the engine-recorded data of resources/native (not in the public tree)" ${_obc_engine_data_default})

set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Network Gui Widgets Svg Test ShaderTools)
# ADS needs the private GUI headers on Linux; Qt >= 6.9 exposes them as a
# separate component that must be found in the consuming scope too.
if(UNIX AND NOT APPLE AND Qt6_VERSION VERSION_GREATER_EQUAL 6.9)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
endif()
# The plugin host bakes stage shaders at run time (QShaderBaker, semi-public API).
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.9)
    find_package(Qt6 REQUIRED COMPONENTS ShaderToolsPrivate)
endif()
qt_standard_project_setup()
# OBC_VULKAN: the Vulkan paths (view channel GPU sharing, ray-traced reflections, the Vulkan
# backend). Qt's own feature, but never on Apple: Metal is the backend there, and Homebrew's Qt
# has the feature (MoltenVK) without the headers being installed.
if(QT_FEATURE_vulkan AND NOT APPLE)
    add_compile_definitions(OBC_VULKAN=1)
else()
    add_compile_definitions(OBC_VULKAN=0)
endif()

include(cmake/Dependencies.cmake)
# The user manual: HTML pages by pandoc (docs/manual, OBC_BUILD_MANUAL).
include(cmake/Manual.cmake)

add_subdirectory(sdk)
add_subdirectory(src)
# SA24: the editor's link graph (cmake/LinkGraph.cmake); the build fails when
# obc-editor reaches a renderer-side library.
include(cmake/LinkGraph.cmake)
obc_write_link_closure(obc-editor ${CMAKE_BINARY_DIR}/link-graph/obc-editor.txt)
obc_write_link_closure(obc-renderer ${CMAKE_BINARY_DIR}/link-graph/obc-renderer.txt)
add_custom_target(obc_check_editor_links ALL
    COMMAND ${CMAKE_COMMAND} -DCLOSURE=${CMAKE_BINARY_DIR}/link-graph/obc-editor.txt "-DFORBIDDEN=${OBC_EDITOR_FORBIDDEN_LINKS}"
            -DNAME=obc-editor -P ${PROJECT_SOURCE_DIR}/cmake/CheckLinks.cmake
    COMMENT "Checking the obc-editor link rule (SA24)" VERBATIM)
add_dependencies(obc-editor obc_check_editor_links)
# The plugin modules, built against the SDK like any third-party plugin (SKB§5.1).
add_subdirectory(plugins ${CMAKE_BINARY_DIR}/plugin-modules)

if(OBC_BUILD_TOOLS)
    add_subdirectory(tools)
endif()

if(OBC_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Packaging (specs/native/split/migration.md SM§5, SA13): the programs, desktop
# entries, plugin bundles and the systemd unit template go into one package,
# integra-obc; the plugin SDK is apart (integra-obc-sdk).
install(TARGETS obc-renderer RUNTIME DESTINATION bin COMPONENT obc-renderer)
if(TARGET obc-display-helper)
    # Run as root through pkexec: libexec (a root-owned /usr/libexec or /usr/local/libexec in a system install).
    install(TARGETS obc-display-helper RUNTIME DESTINATION libexec COMPONENT obc-renderer)
endif()
install(TARGETS obc-editor RUNTIME DESTINATION bin COMPONENT obc-editor BUNDLE DESTINATION . COMPONENT obc-editor)
install(TARGETS obc-db RUNTIME DESTINATION bin COMPONENT obc-db)
# OBC Control (specs/control/README.md): binary (a bundle of its own on macOS), desktop entry, icon.
install(TARGETS obc-control RUNTIME DESTINATION bin COMPONENT obc-control BUNDLE DESTINATION . COMPONENT obc-control)
install(FILES packaging/applications/fun.integra.obc-control.desktop DESTINATION share/applications COMPONENT obc-control)
install(FILES packaging/icons/fun.integra.obc-control.svg DESTINATION share/icons/hicolor/scalable/apps COMPONENT obc-control)
# OBC Database tray (specs/db/tray.md): binary, desktop entry, icon. The
# autostart entry is written by the tray's "Start at login" only (T§4).
install(TARGETS obc-db-tray RUNTIME DESTINATION bin COMPONENT obc-db)
install(FILES packaging/applications/fun.integra.obc-db-tray.desktop DESTINATION share/applications COMPONENT obc-db)
install(FILES packaging/icons/fun.integra.obc-db-tray.svg DESTINATION share/icons/hicolor/scalable/apps COMPONENT obc-db)
install(FILES packaging/applications/fun.integra.obc-editor.desktop DESTINATION share/applications COMPONENT obc-editor)
install(FILES packaging/icons/fun.integra.obc-editor.svg DESTINATION share/icons/hicolor/scalable/apps COMPONENT obc-editor)
install(FILES packaging/icons/fun.integra.obc-renderer.svg DESTINATION share/icons/hicolor/scalable/apps COMPONENT obc-renderer)
install(FILES README.md LICENSE DESTINATION share/doc/integra-obc COMPONENT obc-renderer)
install(FILES LICENSE DESTINATION share/doc/integra-obc-sdk COMPONENT sdk)
install(FILES packaging/applications/fun.integra.obc-renderer.desktop DESTINATION share/applications COMPONENT obc-renderer)
install(FILES packaging/systemd/obc-renderer@.service DESTINATION share/obc/systemd COMPONENT obc-renderer)
# (the plugin bundles install themselves, component `plugins`, sdk/cmake/OBCPlugin.cmake)
set(CPACK_PACKAGE_NAME "integra-obc")
set(CPACK_PACKAGE_VENDOR "INTEGRA Mateusz Ryczko")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "OBC Editor, OBC Renderer, OBC Database and OBC Control")
set(CPACK_PACKAGE_CONTACT "INTEGRA Mateusz Ryczko <noreply@integra.fun>")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_STRIP_FILES ON)
set(CPACK_COMPONENTS_ALL obc-renderer obc-editor obc-db obc-control plugins sdk)
# One package for the programs and the plugins they need: CPack packs a group as one.
foreach(c OBC-RENDERER OBC-EDITOR OBC-DB OBC-CONTROL PLUGINS)
    set(CPACK_COMPONENT_${c}_GROUP "main")
endforeach()
set(CPACK_COMPONENTS_GROUPING ONE_PER_GROUP)
set(CPACK_RPM_COMPONENT_INSTALL ON)
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-only")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
set(CPACK_RPM_PACKAGE_RELOCATABLE OFF)
set(CPACK_RPM_SPEC_MORE_DEFINE "%define _build_id_links none")
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    /usr/share/applications /usr/share/icons /usr/share/icons/hicolor /usr/share/icons/hicolor/scalable
    /usr/share/icons/hicolor/scalable/apps /usr/lib/obc /usr/libexec /usr/share/doc)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_RELEASE 1)
set(CPACK_RPM_PACKAGE_RELEASE 1)
set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
set(CPACK_RPM_MAIN_PACKAGE_NAME "integra-obc")
set(CPACK_DEBIAN_MAIN_PACKAGE_NAME "integra-obc")
# Plugin bundles hold private .so files: not provides.
set(CPACK_RPM_MAIN_PACKAGE_AUTOPROV OFF)
# Plugins of Qt are no link dependencies: the SQLite driver (Ubuntu packs it apart), Wayland.
set(CPACK_RPM_MAIN_PACKAGE_REQUIRES "qt6-qtwayland")
set(CPACK_DEBIAN_MAIN_PACKAGE_DEPENDS "libqt6sql6-sqlite, qt6-wayland")
# 0.1.0 came as five packages; an upgrade replaces them.
set(_obc_old integra-obc-obc-editor integra-obc-obc-renderer integra-obc-obc-db integra-obc-plugins)
list(TRANSFORM _obc_old APPEND " < 0.1.1" OUTPUT_VARIABLE _obc_rpm)
list(JOIN _obc_rpm ", " CPACK_RPM_MAIN_PACKAGE_OBSOLETES)
list(TRANSFORM _obc_old APPEND " (<< 0.1.1)" OUTPUT_VARIABLE _obc_deb)
list(JOIN _obc_deb ", " CPACK_DEBIAN_MAIN_PACKAGE_REPLACES)
set(CPACK_DEBIAN_MAIN_PACKAGE_BREAKS "${CPACK_DEBIAN_MAIN_PACKAGE_REPLACES}")
include(CPack)
