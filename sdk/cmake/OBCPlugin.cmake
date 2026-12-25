# OBC Plugin SDK: obc_add_plugin() (specs/plugins/sdk/build.md, SKB§2).
#
#   obc_add_plugin(<Target>
#       ID          org.example.torus2
#       VERSION     1.2.0
#       CLASSES     GEOMETRY:Torus2 …
#       SOURCES     src/Torus2.cpp …
#       [ICONS      icons/Torus2.svg …]
#       [STAGES     stages/Torus2.glsl …]
#       [SHADERS    shaders/post.frag …]
#       [RESOURCES  dir/file …]
#       [DESCRIPTION "one line"]
#       [MIN_HOST   0.1.0]
#       [REQUIRES   "GEOM 1" …]
#       [LINK       static helper libraries …]
#       [NO_INSTALL])
#
# Builds a MODULE library with the SDK's settings (only the three entry points
# exported, no undefined symbols, no floating-point contraction, a private C++
# runtime) and assembles the bundle <Target>.obcplugin/ (manifest.json,
# bin/<platform>/, icons/, stages/, shaders/) in OBC_PLUGIN_BUNDLE_DIR
# (default: ${CMAKE_BINARY_DIR}/plugins, where a developer host finds it).
include_guard(GLOBAL)

option(OBC_PLUGIN_STATIC_RUNTIME "Link the C++ runtime statically into plugin modules" ON)
set(OBC_PLUGIN_BUNDLE_DIR "${CMAKE_BINARY_DIR}/plugins" CACHE PATH "Where plugin bundles are assembled")
set(OBC_PLUGIN_INSTALL_DIR "lib/obc/plugins" CACHE STRING "Where plugin bundles are installed")
option(OBC_PLUGIN_ALLOW_UNDEFINED "Let modules keep undefined symbols (sanitizer builds, whose runtime lives in the host executable)" OFF)

set(_OBC_PLUGIN_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE INTERNAL "")
# The ABI the headers of this SDK declare (OBC_PLUGIN_ABI_MAJOR.MINOR in obc/plugin.h): the
# version obc_plugin_abi() of OBC_PLUGIN_MODULE returns, written into every manifest.
set(OBC_PLUGIN_ABI "1.21" CACHE INTERNAL "")

# A static C++ runtime needs the static libstdc++ (libstdc++-static on Fedora);
# without it modules use the system's libstdc++ (an allowed dependency, SKB§2.2).
set(_OBC_PLUGIN_STATIC_RUNTIME_OK ON CACHE INTERNAL "")
if(OBC_PLUGIN_STATIC_RUNTIME AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    execute_process(COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=libstdc++.a OUTPUT_VARIABLE _obc_stdcxx OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT IS_ABSOLUTE "${_obc_stdcxx}" OR NOT EXISTS "${_obc_stdcxx}")
        message(STATUS "OBC plugins: no static libstdc++ found, modules link the system C++ runtime")
        set(_OBC_PLUGIN_STATIC_RUNTIME_OK OFF CACHE INTERNAL "")
    endif()
endif()

function(obc_plugin_platform_tag out)
    if(WIN32)
        set(os windows)
    elseif(APPLE)
        set(os macos)
    else()
        set(os linux)
    endif()
    if(APPLE AND CMAKE_OSX_ARCHITECTURES MATCHES ";")
        set(${out} macos-universal PARENT_SCOPE)
        return()
    endif()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
        set(arch arm64)
    else()
        set(arch x86_64)
    endif()
    set(${out} ${os}-${arch} PARENT_SCOPE)
endfunction()

function(obc_add_plugin target)
    cmake_parse_arguments(P "NO_INSTALL" "ID;VERSION;MIN_HOST;DESCRIPTION"
                          "CLASSES;SOURCES;ICONS;STAGES;SHADERS;RESOURCES;REQUIRES;LINK" ${ARGN})
    if(NOT P_ID OR NOT P_VERSION OR NOT P_CLASSES OR NOT P_SOURCES)
        message(FATAL_ERROR "obc_add_plugin(${target}): ID, VERSION, CLASSES and SOURCES are required")
    endif()
    obc_plugin_platform_tag(tag)
    set(bundle "${OBC_PLUGIN_BUNDLE_DIR}/${target}.obcplugin")

    add_library(${target} MODULE ${P_SOURCES})
    target_link_libraries(${target} PRIVATE OBC::PluginSDK ${P_LINK})
    get_property(_obc_langs GLOBAL PROPERTY ENABLED_LANGUAGES)
    if("CXX" IN_LIST _obc_langs) # a C-only module needs no C++ standard (SKB§2.1)
        target_compile_features(${target} PRIVATE cxx_std_17)
    endif()
    set_target_properties(${target} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "${target}"
        POSITION_INDEPENDENT_CODE ON
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        LIBRARY_OUTPUT_DIRECTORY "${bundle}/bin/${tag}"
        RUNTIME_OUTPUT_DIRECTORY "${bundle}/bin/${tag}"
        AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    if(APPLE) # a MODULE is .so by default on macOS; the manifest names .dylib
        set_target_properties(${target} PROPERTIES SUFFIX ".dylib")
    endif()
    if(MSVC)
        target_compile_options(${target} PRIVATE /fp:precise)
    else()
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(${target} PRIVATE "-Wl,--version-script=${_OBC_PLUGIN_CMAKE_DIR}/obc_plugin.map")
        if(NOT OBC_PLUGIN_ALLOW_UNDEFINED) # sanitizer builds: the runtime's symbols come from the host executable
            target_link_options(${target} PRIVATE -Wl,--no-undefined -Wl,-z,defs)
        endif()
        if(OBC_PLUGIN_STATIC_RUNTIME AND _OBC_PLUGIN_STATIC_RUNTIME_OK)
            if("CXX" IN_LIST _obc_langs)
                target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc)
            else()
                target_link_options(${target} PRIVATE -static-libgcc) # a C module has no C++ runtime to link
            endif()
        endif()
    elseif(APPLE)
        # Undefined symbols are an error by default (ld64 deprecates -undefined error).
        target_link_options(${target} PRIVATE "-Wl,-exported_symbols_list,${_OBC_PLUGIN_CMAKE_DIR}/obc_plugin_exports.txt")
    elseif(WIN32 AND NOT MSVC)
        if(NOT OBC_PLUGIN_ALLOW_UNDEFINED)
            target_link_options(${target} PRIVATE -Wl,--no-undefined)
        endif()
        if(OBC_PLUGIN_STATIC_RUNTIME)
            # Not -static: a winpthreads inside every DLL takes a TLS index per load and
            # never frees it, and Windows has 1088. libwinpthread-1.dll sits next to the host.
            target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
    endif()

    # The bundle: manifest (generated, never hand-written), icons, stages, resources.
    set(classes "")
    foreach(c IN LISTS P_CLASSES)
        string(REPLACE ":" ";" kn "${c}")
        list(GET kn 0 kind)
        list(GET kn 1 name)
        set(icon "")
        foreach(i IN LISTS P_ICONS)
            get_filename_component(iname "${i}" NAME_WE)
            if(iname STREQUAL name)
                get_filename_component(ifile "${i}" NAME)
                set(icon ", \"icon\": \"icons/${ifile}\"")
            endif()
        endforeach()
        if(classes)
            string(APPEND classes ",\n")
        endif()
        string(APPEND classes "    { \"kind\": \"${kind}\", \"name\": \"${name}\"${icon} }")
    endforeach()
    set(requires "")
    foreach(r IN LISTS P_REQUIRES)
        if(requires)
            string(APPEND requires ", ")
        endif()
        string(APPEND requires "\"${r}\"")
    endforeach()
    if(NOT P_MIN_HOST)
        set(P_MIN_HOST "0.1.0")
    endif()
    if(WIN32)
        set(binary "bin/${tag}/${target}.dll")
    elseif(APPLE)
        set(binary "bin/${tag}/${target}.dylib")
    else()
        set(binary "bin/${tag}/${target}.so")
    endif()
    file(CONFIGURE OUTPUT "${bundle}/manifest.json" CONTENT [=[{
  "obcPlugin": 1,
  "id": "@P_ID@",
  "name": "@target@",
  "version": "@P_VERSION@",
  "abi": "@OBC_PLUGIN_ABI@",
  "minHost": "@P_MIN_HOST@",
  "description": "@P_DESCRIPTION@",
  "binaries": { "@tag@": "@binary@" },
  "classes": [
@classes@
  ],
  "requires": [ @requires@ ]
}
]=] @ONLY)

    # Icons are copied by their own rules, so that an edited icon reaches the bundle without a
    # relink of the module (a POST_BUILD step runs only when the module is linked again).
    set(copies "")
    foreach(f IN LISTS P_ICONS)
        get_filename_component(abs "${f}" ABSOLUTE)
        get_filename_component(n "${f}" NAME)
        add_custom_command(OUTPUT "${bundle}/icons/${n}"
            COMMAND ${CMAKE_COMMAND} -E copy "${abs}" "${bundle}/icons/${n}"
            DEPENDS "${abs}" VERBATIM)
        target_sources(${target} PRIVATE "${bundle}/icons/${n}")
    endforeach()
    foreach(f IN LISTS P_STAGES)
        get_filename_component(abs "${f}" ABSOLUTE)
        get_filename_component(n "${f}" NAME)
        list(APPEND copies COMMAND ${CMAKE_COMMAND} -E copy_if_different "${abs}" "${bundle}/stages/${n}")
    endforeach()
    foreach(f IN LISTS P_RESOURCES)
        get_filename_component(abs "${f}" ABSOLUTE)
        list(APPEND copies COMMAND ${CMAKE_COMMAND} -E copy_if_different "${abs}" "${bundle}/${f}")
    endforeach()
    if(copies)
        add_custom_command(TARGET ${target} POST_BUILD ${copies} VERBATIM)
    endif()

    # Stage shaders: composed into the SDK's stage template and baked with qsb for
    # every backend of the renderer (SKB§4.4); without qsb the host bakes them at load.
    if(P_STAGES OR P_SHADERS)
        if(NOT OBC_QSB)
            find_program(OBC_QSB qsb HINTS "${Qt6_DIR}/../../../bin" "${Qt6_DIR}/../../../libexec" /usr/lib64/qt6/bin /usr/lib/qt6/bin
                         /opt/local/libexec/qt6/bin) # MacPorts
        endif()
    endif()
    if(P_STAGES AND OBC_QSB AND OBC_STAGE_TEMPLATE)
        foreach(f IN LISTS P_STAGES)
            get_filename_component(abs "${f}" ABSOLUTE)
            get_filename_component(n "${f}" NAME_WE)
            set(composed "${CMAKE_CURRENT_BINARY_DIR}/${target}_stages/${n}.v1.frag")
            set(pack "${bundle}/stages/${n}.v1.frag.qsb")
            add_custom_command(OUTPUT "${pack}"
                COMMAND ${CMAKE_COMMAND} -DTEMPLATE=${OBC_STAGE_TEMPLATE} -DSTAGE=${abs} -DOUT=${composed}
                        -P "${_OBC_PLUGIN_CMAKE_DIR}/OBCComposeStage.cmake"
                COMMAND "${OBC_QSB}" --glsl "120,150,300es,330" --hlsl 50 --msl 12 -o "${pack}" "${composed}"
                DEPENDS "${abs}" "${OBC_STAGE_TEMPLATE}" "${_OBC_PLUGIN_CMAKE_DIR}/OBCComposeStage.cmake"
                COMMENT "Baking the stage ${n} for ${target}" VERBATIM)
            target_sources(${target} PRIVATE "${pack}")
        endforeach()
    endif()
    foreach(f IN LISTS P_SHADERS)
        if(OBC_QSB)
            get_filename_component(abs "${f}" ABSOLUTE)
            get_filename_component(n "${f}" NAME)
            set(pack "${bundle}/shaders/${n}.qsb")
            add_custom_command(OUTPUT "${pack}"
                COMMAND "${OBC_QSB}" --glsl "120,150,300es,330" --hlsl 50 --msl 12 -o "${pack}" "${abs}"
                DEPENDS "${abs}" COMMENT "Baking ${n} for ${target}" VERBATIM)
            target_sources(${target} PRIVATE "${pack}")
        endif()
    endforeach()

    if(NOT P_NO_INSTALL)
        install(DIRECTORY "${bundle}" DESTINATION "${OBC_PLUGIN_INSTALL_DIR}" COMPONENT plugins USE_SOURCE_PERMISSIONS)
    endif()
    set_property(TARGET ${target} PROPERTY OBC_PLUGIN_BUNDLE "${bundle}")
endfunction()

# A static helper library compiled into modules (position-independent, hidden).
function(obc_add_plugin_helper target)
    add_library(${target} STATIC ${ARGN})
    target_link_libraries(${target} PUBLIC OBC::PluginSDK)
    target_compile_features(${target} PUBLIC cxx_std_17)
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden
                                               VISIBILITY_INLINES_HIDDEN ON AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    if(MSVC)
        target_compile_options(${target} PRIVATE /fp:precise)
    else()
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    endif()
endfunction()
