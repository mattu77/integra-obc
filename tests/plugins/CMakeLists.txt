# SKT A1, A2: the ABI layout and the headers.
set(OBC_ABI_ASSERTS "${CMAKE_CURRENT_BINARY_DIR}/abi/abi_asserts.h")
add_custom_command(OUTPUT "${OBC_ABI_ASSERTS}"
    COMMAND ${CMAKE_COMMAND} -DLAYOUT=${PROJECT_SOURCE_DIR}/sdk/abi-layout.json -DOUT=${OBC_ABI_ASSERTS}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/AbiAsserts.cmake
    DEPENDS ${PROJECT_SOURCE_DIR}/sdk/abi-layout.json ${CMAKE_CURRENT_SOURCE_DIR}/AbiAsserts.cmake
    COMMENT "ABI layout checks from sdk/abi-layout.json")
add_library(obc_abi_check_c OBJECT abi_check.c "${OBC_ABI_ASSERTS}")
set_target_properties(obc_abi_check_c PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
add_library(obc_abi_check_cpp17 OBJECT abi_check17.cpp "${OBC_ABI_ASSERTS}")
set_target_properties(obc_abi_check_cpp17 PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON AUTOMOC OFF)
foreach(t obc_abi_check_c obc_abi_check_cpp17)
    target_include_directories(${t} PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include ${CMAKE_CURRENT_BINARY_DIR}/abi)
    target_compile_options(${t} PRIVATE $<$<C_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Werror -pedantic>
                                        $<$<COMPILE_LANG_AND_ID:CXX,GNU,Clang>:-Wall -Wextra -Werror -pedantic>)
endforeach()
add_executable(tst_pluginabi tst_pluginabi.cpp "${OBC_ABI_ASSERTS}" $<TARGET_OBJECTS:obc_abi_check_c> $<TARGET_OBJECTS:obc_abi_check_cpp17>)
target_include_directories(tst_pluginabi PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include ${CMAKE_CURRENT_BINARY_DIR}/abi)
target_link_libraries(tst_pluginabi PRIVATE Qt6::Test)
target_compile_options(tst_pluginabi PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Werror -pedantic>)
add_test(NAME tst_pluginabi COMMAND tst_pluginabi)
add_test(NAME obc_header_hygiene COMMAND ${CMAKE_COMMAND} -DINCLUDE=${PROJECT_SOURCE_DIR}/sdk/include -P ${CMAKE_CURRENT_SOURCE_DIR}/HeaderHygiene.cmake)

# The Modern Particle System's simulation core (specs/plugins/particles.md PRT§1.6, §8): no host,
# no private vectors.
find_package(Threads REQUIRED)
add_executable(tst_particles_core tst_particles_core.cpp)
target_link_libraries(tst_particles_core PRIVATE obc_particles Qt6::Test Threads::Threads)
target_compile_options(tst_particles_core PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_particles_core COMMAND tst_particles_core)
set_tests_properties(tst_particles_core PROPERTIES TIMEOUT 300)

if(NOT OBC_PRIVATE_TESTS)
    return()
endif()

# Tests of the plugin SDK, the host and the modules (specs/plugins/sdk/testing.md SKT).
list(LENGTH OBC_REPOSITORY_PLUGINS OBC_REPOSITORY_CLASSES) # one class per module (SKM§2)
math(EXPR OBC_REPOSITORY_CLASSES "${OBC_REPOSITORY_CLASSES} + ${OBC_REPOSITORY_EXTRA_CLASSES}") # multi-class modules (RealFX)
function(obc_add_plugin_test name)
    add_executable(${name} ${name}.cpp ${OBC_TEST_EXTRA_${name}})
    target_compile_definitions(${name} PRIVATE OBC_REPOSITORY_CLASSES=${OBC_REPOSITORY_CLASSES})
    target_link_libraries(${name} PRIVATE obcrender Qt6::Test ${ARGN})
    target_compile_definitions(${name} PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs"
                               OBC_TEST_DATA="${PROJECT_SOURCE_DIR}/tests/data" OBC_BUILD_DIR="${CMAKE_BINARY_DIR}")
    target_compile_options(${name} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 600 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

set(OBC_TEST_EXTRA_tst_plugin_modules ${PROJECT_SOURCE_DIR}/plugins/function/Advanced_Counter/CounterFormat.cpp)
obc_add_plugin_test(tst_plugin_modules obc_ribbon)
target_include_directories(tst_plugin_modules PRIVATE ${PROJECT_SOURCE_DIR}/plugins/function/Advanced_Counter)


# SKT A5: the loaded classes against the recorded catalogue.
obc_add_plugin_test(tst_plugin_conformance obcnative Qt6::Svg)

# --- the test modules of tst_pluginhost (SKT§1), each in its own directory ------------
set(OBC_FIXTURES_DIR "${CMAKE_BINARY_DIR}/tests/plugin-fixtures")
set(OBC_FIXTURE_TARGETS "")
function(obc_fixture case dir)
    cmake_parse_arguments(F "" "MANIFEST" "CLASSES;DEFS" ${ARGN})
    set(OBC_PLUGIN_BUNDLE_DIR "${OBC_FIXTURES_DIR}/${dir}")
    string(TOUPPER "${case}" up)
    obc_add_plugin(Fixture_${case}
        ID          org.integra.obc.test.${case}
        VERSION     1.0.0
        DESCRIPTION "test module ${case}"
        CLASSES     ${F_CLASSES}
        SOURCES     fixtures/fixture.cpp
        NO_INSTALL)
    target_compile_definitions(Fixture_${case} PRIVATE FIXTURE_${up} FIXTURE_NAME="${case}" FIXTURE_ID="org.integra.obc.test.${case}" ${F_DEFS})
    target_compile_options(Fixture_${case} PRIVATE -Wno-unused-function)
    if(F_MANIFEST)
        file(WRITE "${OBC_PLUGIN_BUNDLE_DIR}/Fixture_${case}.obcplugin/manifest.json" "${F_MANIFEST}")
    endif()
    set(OBC_FIXTURE_TARGETS ${OBC_FIXTURE_TARGETS} Fixture_${case} PARENT_SCOPE)
endfunction()

function(obc_fixture_manifest out case abi binaries classes)
    set(${out} "{ \"obcPlugin\": 1, \"id\": \"org.integra.obc.test.${case}\", \"name\": \"Fixture_${case}\", \"version\": \"1.0.0\", \"abi\": \"${abi}\", \"binaries\": ${binaries}, \"classes\": [ ${classes} ] }\n" PARENT_SCOPE)
endfunction()

obc_plugin_platform_tag(fx_tag)
if(WIN32)
    set(fx_ext dll)
    set(fx_other linux-x86_64)
elseif(APPLE)
    set(fx_ext dylib)
    set(fx_other linux-x86_64)
else()
    set(fx_ext so)
    set(fx_other windows-x86_64)
endif()
set(fn "CONTAINER_FUNCTION:FixtureFunction")
set(fnjson "{ \"kind\": \"CONTAINER_FUNCTION\", \"name\": \"FixtureFunction\" }")
obc_fixture(ok_function ok_function CLASSES ${fn})
obc_fixture(ok_geometry ok_geometry CLASSES GEOMETRY:FixtureGeometry DEFS FIXTURE_GEOMETRY_ONLY)
obc_fixture(ok_shader ok_shader CLASSES SHADER:FixtureShader DEFS FIXTURE_SHADER_ONLY)
obc_fixture(abi_major0 refused CLASSES ${fn} DEFS "FIXTURE_ABI=OBC_ABI_VERSION(0,9)")
obc_fixture_manifest(m abi_major2 "2.0" "{ \"${fx_tag}\": \"bin/${fx_tag}/Fixture_abi_major2.${fx_ext}\" }" "${fnjson}")
obc_fixture(abi_major2 refused CLASSES ${fn} DEFS "FIXTURE_ABI=OBC_ABI_VERSION(2,0)" MANIFEST "${m}")
obc_fixture_manifest(m abi_minor_newer "1.24" "{ \"${fx_tag}\": \"bin/${fx_tag}/Fixture_abi_minor_newer.${fx_ext}\" }" "${fnjson}")
obc_fixture(abi_minor_newer refused CLASSES ${fn} DEFS "FIXTURE_ABI=OBC_ABI_VERSION(1,24)" MANIFEST "${m}")
# A module built for ABI 1.0 (before the DATA table and on_data) loads in the 1.1 host (SKA§13).
obc_fixture_manifest(m abi10 "1.0" "{ \"${fx_tag}\": \"bin/${fx_tag}/Fixture_abi10.${fx_ext}\" }" "${fnjson}")
obc_fixture(abi10 ok_abi10 CLASSES ${fn} DEFS "FIXTURE_ABI=OBC_ABI_VERSION(1,0)" MANIFEST "${m}")
obc_fixture_manifest(m manifest_mismatch "1.0" "{ \"${fx_tag}\": \"bin/${fx_tag}/Fixture_manifest_mismatch.${fx_ext}\" }"
                     "${fnjson}, { \"kind\": \"CONTAINER_FUNCTION\", \"name\": \"FixtureMissing\" }")
obc_fixture(manifest_mismatch refused CLASSES ${fn} MANIFEST "${m}")
obc_fixture(manifest_bad refused CLASSES ${fn} MANIFEST "{ \"obcPlugin\": 1, \"id\": ")
obc_fixture_manifest(m no_platform_binary "1.0" "{ \"${fx_other}\": \"bin/${fx_other}/Fixture_no_platform_binary.bin\" }" "${fnjson}")
obc_fixture(no_platform_binary refused CLASSES ${fn} MANIFEST "${m}")
obc_fixture(no_entry refused CLASSES ${fn})
if(APPLE) # ld64 refuses an exported-symbols list naming symbols the module lacks
    get_target_property(fx_opts Fixture_no_entry LINK_OPTIONS)
    list(FILTER fx_opts EXCLUDE REGEX "exported_symbols_list")
    set_target_properties(Fixture_no_entry PROPERTIES LINK_OPTIONS "${fx_opts}")
endif()
obc_fixture(init_fail refused CLASSES ${fn})
obc_fixture(bad_class refused CLASSES ${fn} "CONTAINER_FUNCTION:bad name" CONTAINER_FUNCTION:FixtureDup CONTAINER_FUNCTION:FixtureMinMax
                                      CONTAINER_FUNCTION:FixtureWrong IMAGE:FixtureImage)
obc_fixture(needs_iface refused CLASSES ${fn} CONTAINER_FUNCTION:FixtureNeedsGpu)
obc_fixture(dup_user dup/user CLASSES ${fn} DEFS FIXTURE_VERSION=1)
obc_fixture(dup_system1 dup/system CLASSES ${fn} DEFS FIXTURE_VERSION=2)
obc_fixture(dup_system2 dup/system CLASSES ${fn} DEFS FIXTURE_VERSION=3)
foreach(c crash_execute crash_on_load crash_init throw_execute fail_execute slow_execute nan_writer alloc_execute null_execute)
    obc_fixture(${c} ${c} CLASSES ${fn})
endforeach()
obc_fixture(crash_build_worker crash_build_worker CLASSES GEOMETRY:FixtureGeometry DEFS FIXTURE_GEOMETRY_ONLY)
obc_fixture(huge_mesh huge_mesh CLASSES GEOMETRY:FixtureGeometry DEFS FIXTURE_GEOMETRY_ONLY)
add_custom_target(obc_plugin_fixtures DEPENDS ${OBC_FIXTURE_TARGETS})

obc_add_plugin_test(tst_pluginhost)
add_dependencies(tst_pluginhost obc_plugin_fixtures)
target_compile_definitions(tst_pluginhost PRIVATE OBC_FIXTURES_DIR="${OBC_FIXTURES_DIR}")

# Particles (SKA§34): the test bundle (not installed) and the host side of PRTC, simulate and RENDERER_SHADER.
set(OBC_PARTICLE_PLUGINS_DIR "${CMAKE_BINARY_DIR}/tests/plugin-particles")
set(OBC_PLUGIN_BUNDLE_DIR "${OBC_PARTICLE_PLUGINS_DIR}")
obc_add_plugin(TestParticles
    ID          org.integra.obc.test.particles
    VERSION     1.0.0
    DESCRIPTION "test particle classes"
    CLASSES     GEOMETRY:TestParticleGeometry RENDERER_SHADER:TestParticleShader
    SOURCES     particles/TestParticles.cpp
    NO_INSTALL)
unset(OBC_PLUGIN_BUNDLE_DIR)
obc_add_plugin_test(tst_plugin_particles obcnative obccore)
add_dependencies(tst_plugin_particles TestParticles)
target_compile_definitions(tst_plugin_particles PRIVATE OBC_PARTICLE_PLUGINS_DIR="${OBC_PARTICLE_PLUGINS_DIR}")
# The Modern Particle System module against the measured scenes and icons (particles.md §11).
obc_add_plugin_test(tst_plugin_particlesystem obcnative obccore obc_particles)
add_dependencies(tst_plugin_particlesystem ParticleSystem Cube)

# SKT A10, A11 (and the A12 pass timing): overheads, the counting allocator, NB-2 / NB-P.
obc_add_plugin_test(tst_plugin_perf obcnative)
add_dependencies(tst_plugin_perf obc_plugin_fixtures)
# About a minute (NB-P V4 + V3 generated, 10 000 instances); the limits leave room for a loaded machine.
set_tests_properties(tst_plugin_perf PROPERTIES TIMEOUT 600 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTEST_FUNCTION_TIMEOUT=500000")

# SKT A3: the five SDK examples built against the installed package only, then loaded.
set(OBC_SDK_OUTOFTREE "${CMAKE_BINARY_DIR}/tests/sdk-outoftree")
add_test(NAME sdk_outoftree_build
         COMMAND ${CMAKE_COMMAND} -DBUILD_DIR=${CMAKE_BINARY_DIR} -DOUT=${OBC_SDK_OUTOFTREE}
                 -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER} -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/SdkOutOfTree.cmake)
set_tests_properties(sdk_outoftree_build PROPERTIES FIXTURES_SETUP sdk_outoftree TIMEOUT 900)
obc_add_plugin_test(tst_sdk_examples)
set_property(TEST tst_sdk_examples APPEND PROPERTY ENVIRONMENT "OBC_SDK_EXAMPLES_DIR=${OBC_SDK_OUTOFTREE}/plugins")
set_tests_properties(tst_sdk_examples PROPERTIES FIXTURES_REQUIRED sdk_outoftree)

# SKT A9: two scenes on two threads (the data-race check under -fsanitize=thread).
obc_add_plugin_test(tst_plugin_threads)
set_tests_properties(tst_plugin_threads PROPERTIES TIMEOUT 1800)

# Plugin batches B2 / B3 against their numeric probe sets (specs/plugins/README.md §2).
set(OBC_TEST_EXTRA_tst_plugin_b23 ${PROJECT_SOURCE_DIR}/plugins/function/JacK/JackFormat.cpp)
obc_add_plugin_test(tst_plugin_b23 obcnative)
target_include_directories(tst_plugin_b23 PRIVATE ${PROJECT_SOURCE_DIR}/plugins/function/JacK)
# Batch B4a (PB4A): Extrude and the TextFX family; the TFx timing kit is also tested directly.
obc_add_plugin_test(tst_plugin_b4a obcnative obc_textfx)
# Batch B4b (PB4B): the 15 geometry plugins against b4b_geometry.json.
obc_add_plugin_test(tst_plugin_b4b obcnative)
# 2DRibbon against its geometry vectors and its parameter side effects (specs/plugins/2dribbon.md).
obc_add_plugin_test(tst_plugin_2dribbon obcnative obc_ribbon)
# Batch B4c (PB4C): the container effects and the Cloner against b4c_cfx.json / b4c_cloner.json.
obc_add_plugin_test(tst_plugin_b4c obcnative obc_containerfx)
# Batch B4d (PB4D): the text and time tools against b4d_text.json / b4d_clock.json.
obc_add_plugin_test(tst_plugin_b4d obcnative obc_texttools)

# Batch B4e (PB4E): the container tools against b4e_tools.json / b4e_render.json.
obc_add_plugin_test(tst_plugin_b4e obcnative obc_containerfx obc_containertools)

# RealFX (PRT§1, §8): the host-independent particle simulation core of plugins/common/realfx.
obc_add_plugin_test(tst_plugin_realfx obc_realfx)
# The RealFX bundle on the host (PRT§0 … §8): registration, storage, simulation, V3 frames.
obc_add_plugin_test(tst_plugin_realfx_bundle obcnative obccore)
add_dependencies(tst_plugin_realfx_bundle RealFX)
foreach(rhi gl vulkan)
    add_test(NAME tst_plugin_realfx_bundle_${rhi} COMMAND tst_plugin_realfx_bundle frames)
    set_tests_properties(tst_plugin_realfx_bundle_${rhi} PROPERTIES TIMEOUT 600 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=${rhi}")
endforeach()

# Batch B4g (PB4G): the classic shader plugins against b4g_shaders.json.
obc_add_plugin_test(tst_plugin_b4g obcnative)

# Batch B4h (PB4H): the texture tools against b4h_texture.json.
obc_add_plugin_test(tst_plugin_b4h obcnative obc_texturekit)

# Batch B4i (PB4I): the DataPool plugins I against b4i_data.json.
obc_add_plugin_test(tst_plugin_b4i obcnative)

# Batch TS (PTS§6): ControlImage's Texture Slot / PBR targets (SCEN 6, ABI 1.9).
obc_add_plugin_test(tst_plugin_ts obcnative)

# Batch C1 (PCT§6): the six Control plugins on the native interpreter path against c1_control.json
# (SCEN 7 / CMND 2, ABI 1.10).
obc_add_plugin_test(tst_plugin_c1 obcnative)

# Batch C2 (PC2§8): ControlNum, ControlList, ControlCondition, ControlContainer on the native
# interpreter path against c2_control.json (SCEN 8, ABI 1.11).
obc_add_plugin_test(tst_plugin_c2 obcnative)

# Batch C3 (PC3§15): the Control plugins II, FieldRenamer and the Presets scene plugin on the native
# interpreter path against c3_control.json.
obc_add_plugin_test(tst_plugin_c3 obcnative)

# Batch C4 (PC4C§13): the data / action Control plugins, DataStructure, DataAction and the engine-wide
# DataPool field table on the native interpreter path against c4_control.json (DATA 3, ABI 1.12).
obc_add_plugin_test(tst_plugin_c4 obcnative)

# Batch B4j (PB4J§20): the DataPool plugins II and DataMaterialTable on the native interpreter path
# against b4j_data.json.
obc_add_plugin_test(tst_plugin_b4j obcnative)

# Batch B4k (PB4K§18): the DataPool plugins III, DataStructure scoping, the shared action runner and
# DataMaterialTable's stored rows on the native interpreter path against b4k_data.json (PARM 2, ABI 1.13).
obc_add_plugin_test(tst_plugin_b4k obcnative)
# Batch B4m (PB4M): tickers and charts I against vectors/b4m/ (SCEN 9, ABI 1.14).
obc_add_plugin_test(tst_plugin_b4m obcnative)
# Batch B4n (PB4N): charts II (stack managers, VisualDataTools data plugins, Presenter, ControlChart /
# ControlBars / ControlPie) against vectors/b4n/ (DATA 4 shared memory, ABI 1.15).
obc_add_plugin_test(tst_plugin_b4n obcnative)
