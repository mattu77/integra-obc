add_library(bcfakeengine STATIC FakeEngine.cpp FakeEngine.h)
target_link_libraries(bcfakeengine PUBLIC Qt6::Core Qt6::Network)
target_include_directories(bcfakeengine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

function(obc_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE obccore bcfakeengine Qt6::Test ${ARGN} $<$<PLATFORM_ID:Windows>:ws2_32>)
    target_compile_definitions(${name} PRIVATE
        OBC_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
        OBC_TEST_OUT_DIR="${CMAKE_CURRENT_BINARY_DIR}"
        OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs")
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES
        TIMEOUT 60
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

# OBC's own templates and catalogue (the build without OBC_ENGINE_DATA): everything the test
# uses is made by OBC itself; it reads no recorded scene, catalogue, vector or fixture. With
# the engine-recorded data compiled in it skips.
add_executable(tst_own_data tst_own_data.cpp)
target_link_libraries(tst_own_data PRIVATE obcnative Qt6::Test Qt6::Gui)
target_compile_options(tst_own_data PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_own_data COMMAND tst_own_data)
set_tests_properties(tst_own_data PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The editor's update check: version comparison and the releases answer (no network).
add_executable(tst_update_check tst_update_check.cpp ${PROJECT_SOURCE_DIR}/src/app/UpdateCheck.cpp ${PROJECT_SOURCE_DIR}/src/app/UpdateCheck.h)
target_include_directories(tst_update_check PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(tst_update_check PRIVATE Qt6::Test Qt6::Widgets Qt6::Network)
target_compile_definitions(tst_update_check PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_options(tst_update_check PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_update_check COMMAND tst_update_check)
set_tests_properties(tst_update_check PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The user manual in the programs (docs/manual, src/help): the help viewer opens the generated
# HTML at every context-help id, the anchors, links and pictures resolve, F1 opens the focused
# panel's page. Skips when the manual is not built (no pandoc).
add_executable(tst_manual tst_manual.cpp)
target_link_libraries(tst_manual PRIVATE obchelp Qt6::Test Qt6::Widgets)
target_compile_definitions(tst_manual PRIVATE OBC_MANUAL_BUILD_DIR="${OBC_MANUAL_BUILD_DIR}"
    OBC_SOURCE_DIR="${PROJECT_SOURCE_DIR}" OBC_MANUAL_BUILT=$<BOOL:${OBC_MANUAL_BUILT}>
    OBC_PLUGIN_BUILD_DIR="${CMAKE_BINARY_DIR}/plugins")
target_compile_options(tst_manual PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
if(TARGET obc_manual)
    add_dependencies(tst_manual obc_manual)
endif()
add_test(NAME tst_manual COMMAND tst_manual)
set_tests_properties(tst_manual PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The command-line reference (docs/manual/command-line.md): every option the installed
# programs print with --help is in the chapter (tools/manual/command-line.py makes its tables).
add_executable(tst_manual_cli tst_manual_cli.cpp)
target_link_libraries(tst_manual_cli PRIVATE Qt6::Test Qt6::Core)
target_compile_options(tst_manual_cli PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
target_compile_definitions(tst_manual_cli PRIVATE OBC_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
foreach(_cli IN ITEMS obc-editor:OBC_EDITOR_EXE obc-renderer:OBC_RENDERER_EXE obc-db:OBC_DB_EXE obc-db-tray:OBC_DB_TRAY_EXE
                      obc-control:OBC_CONTROL_EXE obc-plugin-check:OBC_PLUGIN_CHECK_EXE)
    string(REPLACE ":" ";" _pair "${_cli}")
    list(GET _pair 0 _target)
    list(GET _pair 1 _define)
    if(TARGET ${_target})
        target_compile_definitions(tst_manual_cli PRIVATE ${_define}="$<TARGET_FILE:${_target}>")
        add_dependencies(tst_manual_cli ${_target})
    else()
        target_compile_definitions(tst_manual_cli PRIVATE ${_define}="")
    endif()
endforeach()
add_test(NAME tst_manual_cli COMMAND tst_manual_cli)
set_tests_properties(tst_manual_cli PROPERTIES TIMEOUT 180)

# The Scene Tree's top bar (src/app/OverflowRow.cpp): the buttons that do not fit the dock's
# width go into a "»" menu; nothing overlaps at the default width or narrower.
add_executable(tst_overflow_row tst_overflow_row.cpp ${PROJECT_SOURCE_DIR}/src/app/OverflowRow.cpp
    ${PROJECT_SOURCE_DIR}/src/app/OverflowRow.h)
target_include_directories(tst_overflow_row PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(tst_overflow_row PRIVATE Qt6::Test Qt6::Widgets)
target_compile_options(tst_overflow_row PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_overflow_row COMMAND tst_overflow_row)
set_tests_properties(tst_overflow_row PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The editor's Configuration pages (Clip players, Live Input, Output Formats, Video Output), the
# compile status of the Script Editor and Font Management's faces against FakeEngine.
add_executable(tst_config_gui tst_config_gui.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/ClipPlayersPage.cpp ${PROJECT_SOURCE_DIR}/src/app/m6/LiveInputsPage.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/OutputFormatsPage.cpp ${PROJECT_SOURCE_DIR}/src/app/m6/VideoOutputPage.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/FontManagementDock.cpp ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_config_gui PROPERTIES AUTORCC ON)
target_include_directories(tst_config_gui PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_config_gui PRIVATE obccore obchelp bcfakeengine Qt6::Test Qt6::Widgets Qt6::Svg)
target_compile_options(tst_config_gui PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_config_gui COMMAND tst_config_gui)
set_tests_properties(tst_config_gui PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# --- Tests that need nothing outside the published tree -----------------------------
# The other tests read the private specification vectors (specs/) and are registered
# only when that directory is present.
set(OBC_PRIVATE_TESTS OFF)
if(IS_DIRECTORY "${PROJECT_SOURCE_DIR}/specs/format")
    set(OBC_PRIVATE_TESTS ON)
endif()

function(obc_add_codec_test name)
    add_executable(${name} ${name}.cpp CodecTestUtil.h)
    target_link_libraries(${name} PRIVATE obccodec Qt6::Test ${ARGN})
    target_compile_definitions(${name} PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs")
    target_compile_options(${name} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 600 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

function(obc_add_render_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE obcrender Qt6::Test ${ARGN})
    target_compile_definitions(${name} PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs")
    target_compile_options(${name} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

function(obc_add_output_test name)
    add_executable(${name} ${name}.cpp RawClient.h)
    target_link_libraries(${name} PRIVATE Qt6::Test ${ARGN})
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(${name} PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs"
        OBC_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}" OBC_TEST_OUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_options(${name} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 600 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

function(obc_add_split_test name)
    add_executable(${name} ${name}.cpp RawClient.h RendererProcess.h
        ${PROJECT_SOURCE_DIR}/src/app/EngineBackend.cpp ${PROJECT_SOURCE_DIR}/src/app/RemoteFiles.cpp ${PROJECT_SOURCE_DIR}/src/app/ProcessLauncher.cpp
        ${PROJECT_SOURCE_DIR}/src/app/EngineSelection.cpp ${PROJECT_SOURCE_DIR}/src/platform/EngineHost.h)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src/app ${PROJECT_SOURCE_DIR}/src)
    target_link_libraries(${name} PRIVATE obccore obcserver obcviewclient Qt6::Test Qt6::Widgets ${ARGN})
    target_compile_definitions(${name} PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs" OBC_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
        OBC_TEST_OUT_DIR="${CMAKE_CURRENT_BINARY_DIR}" OBC_RENDERER_EXE="$<TARGET_FILE:obc-renderer>" OBC_VERSION="${PROJECT_VERSION}")
    target_compile_options(${name} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_dependencies(${name} obc-renderer)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 900 RUN_SERIAL ON
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
endfunction()

obc_add_test(tst_replyparser)
obc_add_test(tst_binarylink Qt6::Gui)
obc_add_test(tst_cdr)
obc_add_codec_test(tst_codec_fbx)
target_compile_definitions(tst_codec_fbx PRIVATE OBC_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
obc_add_render_test(tst_env_float)
# Material definitions by reference (format/scene-data.md §6.2) and material
# inheritance from geometry-less containers, V4 and V3.
obc_add_render_test(tst_md_ref obcnative)
# The references of a scene survive load → save wherever they are held (format/scene-data.md
# §3.4): V4 text font faces, unknown holders, references no holder names, copies between
# scenes, material definition assets with textures.
add_executable(tst_ref_keep tst_ref_keep.cpp)
target_link_libraries(tst_ref_keep PRIVATE obcnative Qt6::Test Qt6::Gui)
target_compile_options(tst_ref_keep PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_ref_keep COMMAND tst_ref_keep)
set_tests_properties(tst_ref_keep PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# V4 text, milestone M1 (specs/render/text-v4.md): the stored table, font faces in the link
# list, vertical metrics, letter spacing, bounding box types and the commands. Synthetic scenes
# and the free DejaVu Sans only.
add_executable(tst_text_v4 tst_text_v4.cpp TextV4TestUtil.h)
target_link_libraries(tst_text_v4 PRIVATE obcnative Qt6::Test Qt6::Gui)
target_compile_options(tst_text_v4 PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_text_v4 COMMAND tst_text_v4)
set_tests_properties(tst_text_v4 PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# V4 text M2, renderer (render/text-v4.md TV§3.5, §4.4): the font library commands, the face
# object's properties, a text whose face or font file is missing, a character the face lacks.
add_executable(tst_text_v4_faces tst_text_v4_faces.cpp TextV4TestUtil.h)
target_link_libraries(tst_text_v4_faces PRIVATE obcnative Qt6::Test Qt6::Gui)
target_compile_options(tst_text_v4_faces PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_text_v4_faces COMMAND tst_text_v4_faces)
set_tests_properties(tst_text_v4_faces PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# V4 text, milestones M5 and M6 (specs/render/text-v4.md §5.6–5.8): automatic font size, tabs,
# vertical orientation with column progression, script direction with bidirectional text, their
# commands, and both rendering methods drawing these layouts. DejaVu Sans only.
obc_add_render_test(tst_text_v4_layout obcnative)
target_sources(tst_text_v4_layout PRIVATE TextV4TestUtil.h)
target_include_directories(tst_text_v4_layout PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# V4 text M3 (render/text-v4.md TV§5.1, §7.1, §7.3): shaping, the Sharp method's curve store and
# drawing, the text colour with a V4 material. DejaVu Sans only; also through Vulkan.
obc_add_render_test(tst_text_v4_sharp obcnative)
target_sources(tst_text_v4_sharp PRIVATE TextV4TestUtil.h)
target_include_directories(tst_text_v4_sharp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME tst_text_v4_sharp_vulkan COMMAND tst_text_v4_sharp)
set_tests_properties(tst_text_v4_sharp_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# V4 text M8 and the rest of M4 (render/text-v4.md TV§7.1, §7.2, §8): font effects, Draw as
# Texture, Cubic texture coordinates. DejaVu Sans only; also through Vulkan.
obc_add_render_test(tst_text_v4_effects obcnative)
target_sources(tst_text_v4_effects PRIVATE TextV4TestUtil.h)
target_include_directories(tst_text_v4_effects PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tst_text_v4_effects_vulkan COMMAND tst_text_v4_effects)
set_tests_properties(tst_text_v4_effects_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# The orthogonal camera on the native interpreter (render/camera.md RC§5): VIEW switch,
# projection, frustum save / load round trip, the rendered frame.
obc_add_render_test(tst_ortho_camera obcnative)
# The classic SoftMask shader plugin as measured (plugins/shaders.md PSH§2): frames of V3 scenes
# against the law evaluated on the CPU, screen space, descendants, trackedObject, SHADER*ACTIVE
# (0336), the commands and the stored form. Its expectations are the law's own; also on the
# OpenGL and Vulkan backends.
obc_add_render_test(tst_softmask obcnative)
target_sources(tst_softmask PRIVATE SoftMaskTestUtil.h)
target_include_directories(tst_softmask PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tst_softmask_opengl COMMAND tst_softmask)
set_tests_properties(tst_softmask_opengl PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=opengl")
add_test(NAME tst_softmask_vulkan COMMAND tst_softmask)
set_tests_properties(tst_softmask_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# A classic shader stage that lowers alpha (plugins/sdk/api.md SKA§32, render/scene-graph.md RG§2.1):
# a SoftMask drawing goes with the blended items, so a transparent item behind it shows through its
# masked part; colour filters stay opaque; the playback fast path agrees.
obc_add_render_test(tst_stage_alpha obcnative)
target_sources(tst_stage_alpha PRIVATE SoftMaskTestUtil.h)
target_include_directories(tst_stage_alpha PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# The V3 draw sequence (specs/render/scene-graph.md RG§2): opaque and blended items in one
# far → near sequence, a coplanar opaque item later in the tree over a blended one; V4 unchanged.
obc_add_render_test(tst_v3_draw_sequence obcnative)
target_sources(tst_v3_draw_sequence PRIVATE SoftMaskTestUtil.h)
target_include_directories(tst_v3_draw_sequence PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Mask Source / Mask Target and the V4 Masking built-in as measured (render/masks.md RK): frames
# of V3 and V4 scenes against the rule of the layers evaluated on the CPU, the source's alpha
# threshold, inheritance, the layer budget, the per-sample edge, the editor's view, the Masking
# weights, the commands and the stored form. Its expectations are the rule's own; also on the
# OpenGL and Vulkan backends.
obc_add_render_test(tst_masks obcnative)
target_sources(tst_masks PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_masks PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tst_masks_opengl COMMAND tst_masks)
set_tests_properties(tst_masks_opengl PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=opengl")
add_test(NAME tst_masks_vulkan COMMAND tst_masks)
set_tests_properties(tst_masks_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Window Mask as measured (plugins/window-mask.md PWM): the rectangle's law (separate truncation,
# the bottom anchor, single precision, degenerate sizes), what is clipped (own geometry and the
# subtree, nesting replaces), tracking in V3 and V4 with its fallbacks, Mask Source / Target
# inside the window, the whole-pixel edge, the commands and the stored form with the V3
# write-back. Its expectations are the law's own; also on the OpenGL and Vulkan backends.
obc_add_render_test(tst_window_mask obcnative)
target_sources(tst_window_mask PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_window_mask PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tst_window_mask_opengl COMMAND tst_window_mask)
set_tests_properties(tst_window_mask_opengl PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=opengl")
add_test(NAME tst_window_mask_vulkan COMMAND tst_window_mask)
set_tests_properties(tst_window_mask_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# TextBG with the PARENT target and empty targets as measured (plugins/text-functions.md
# PTX§3.1): the parent's own box, the image quad, the group parent, the empty classic text,
# Hide On Empty, no target; results read from the scene mirror after its function pass.
obc_add_render_test(tst_textbg_parent obcnative)
target_sources(tst_textbg_parent PRIVATE SoftMaskTestUtil.h)
target_include_directories(tst_textbg_parent PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# The Noggi crop against alignment and stretch as measured (render/geometry-plugins.md RP§1.1):
# the result's box and the box of its pixels, V3 and V4.
obc_add_render_test(tst_noggi_crop obcnative)
target_sources(tst_noggi_crop PRIVATE NoggiCropTestUtil.h MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_noggi_crop PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# A Noggi with width or height 0 (render/geometry-plugins.md RP§1.2): the size grows to the radii,
# zero-length edges, nothing without radii; V3 and V4.
obc_add_render_test(tst_noggi_zero_size obcnative)
target_sources(tst_noggi_zero_size PRIVATE NoggiZeroSizeTestUtil.h NoggiCropTestUtil.h MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_noggi_zero_size PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Expert render modes and the scene depth function by their laws (render/expert-blending.md XB,
# render/scene-graph.md RG§2.2): commands, stored fields through save and load, pixels.
obc_add_render_test(tst_expert_render_modes obcnative)
target_sources(tst_expert_render_modes PRIVATE ExpertBlendTestUtil.h MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_expert_render_modes PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tst_expert_render_modes_vulkan COMMAND tst_expert_render_modes)
set_tests_properties(tst_expert_render_modes_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Scene background, render sequence and camera aspect as measured (render/render-sequence.md RQ§2,
# §3): fill and key per render sequence in V3 and V4, the background image's key, the camera
# aspect's projection, stored fields and icon size.
obc_add_render_test(tst_render_sequence obcnative)
target_sources(tst_render_sequence PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_render_sequence PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# A classic texture's alpha in V3 scenes (render/textures.md RT§2.5): every environment, with and
# without material, the image quad, texture position, an image with a few transparent texels.
obc_add_render_test(tst_texture_alpha_v3 obcnative)
target_sources(tst_texture_alpha_v3 PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_texture_alpha_v3 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Alpha, luminance and luminance-alpha images (render/textures.md RT§2.5.1): decoding and the
# environment table of their format.
obc_add_render_test(tst_image_formats obcnative)
target_sources(tst_image_formats PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_image_formats PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
obc_add_render_test(tst_dynamic_texture obcnative)
target_sources(tst_dynamic_texture PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_dynamic_texture PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
obc_add_render_test(tst_merged_materials obcnative)
target_sources(tst_merged_materials PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_merged_materials PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# The classic FilterColorBalance and FilterBlur shader plugins as measured (plugins/shaders.md
# PSH§1, plugins/b4g.md PB4G§2.1): frames of V3 scenes against the laws evaluated on the CPU
# (generated textures only), the texture-sample operand, descendants, the commands and the stored
# forms; also on the OpenGL and Vulkan backends.
foreach(t tst_filtercolorbalance tst_filterblur)
    obc_add_render_test(${t} obcnative)
    target_sources(${t} PRIVATE ShaderFilterTestUtil.h SoftMaskTestUtil.h)
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
    set_tests_properties(${t} PROPERTIES TIMEOUT 300)
    add_test(NAME ${t}_opengl COMMAND ${t})
    set_tests_properties(${t}_opengl PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=opengl")
    add_test(NAME ${t}_vulkan COMMAND ${t})
    set_tests_properties(${t}_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
endforeach()
# Classic multitexturing (render/multitexture.md MTX): the commands and their stored fields, a
# byte-identical round trip, and frames of V3 scenes against the law on the CPU (inheritance,
# units 1 – 4 with every environment, INTERPOLATE, MultiTextureBlend); generated images only.
obc_add_render_test(tst_multitexture obcnative)
target_sources(tst_multitexture PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_multitexture PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tst_multitexture_opengl COMMAND tst_multitexture)
set_tests_properties(tst_multitexture_opengl PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=opengl")
# The classic LINEAR tile of a non-square image (RT§2.2, R-T4) and the unlit classic material's
# stored colour (RM§3, S§9.1), as measured on 2026-12-16; generated images only.
obc_add_render_test(tst_classic_tile_unlit obcnative)
target_sources(tst_classic_tile_unlit PRIVATE ShaderFilterTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_classic_tile_unlit PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tst_classic_tile_unlit_opengl COMMAND tst_classic_tile_unlit)
set_tests_properties(tst_classic_tile_unlit_opengl PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=opengl")
# Ray-traced reflections (render/v4/rt-reflections.md, an OBC extension): on the default
# backend (the ray-traced cases skip without such a device), and the fallback on OpenGL.
obc_add_render_test(tst_rt_reflections)
set_tests_properties(tst_rt_reflections PROPERTIES TIMEOUT 600)
add_test(NAME tst_rt_reflections_vulkan COMMAND tst_rt_reflections)
set_tests_properties(tst_rt_reflections_vulkan PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# The obcscript unit tests that need no corpus.
foreach(t lexer format host)
    obc_add_test(tst_script_${t} obcscript)
    target_compile_options(tst_script_${t} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
endforeach()
obc_add_output_test(tst_program_clock obcprogram)
# Post rendering (specs/output/post.md PR§7): the PostWriter clip / image-sequence writer and its caps probe.
obc_add_output_test(tst_post_writer obcvideocodec Qt6::Gui)
set_tests_properties(tst_post_writer PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: built without FFmpeg")
obc_add_output_test(tst_console_ring obcconsole)
obc_add_output_test(tst_console_format obcconsole)
# The program monitor's picture (SV§6.2 SURFACE_MODE): fill, key, both, shaped / unshaped.
add_executable(tst_monitor_blit tst_monitor_blit.cpp)
target_include_directories(tst_monitor_blit PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tst_monitor_blit PRIVATE obcviewchannel Qt6::Test Qt6::Gui Qt6::GuiPrivate)
add_test(NAME tst_monitor_blit COMMAND tst_monitor_blit)
set_tests_properties(tst_monitor_blit PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The plugin tests and the plugin path of every test registered so far, then the tests
# of a spawned obc-renderer.
macro(obc_tests_after_plugins)
    # --- the plugin SDK (specs/plugins/sdk/testing.md) and the plugin path ---------------
    add_subdirectory(plugins)
    # Every test that loads scenes finds the repository's modules in <build>/plugins
    # (SKB§5.1); obc_plugins_present fails early when a bundle is missing (SKT§2).
    add_test(NAME obc_plugins_present COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_BINARY_DIR}/plugins
             "-DNAMES=${OBC_REPOSITORY_PLUGINS}" -P ${CMAKE_CURRENT_SOURCE_DIR}/plugins/CheckBundles.cmake)
    set_tests_properties(obc_plugins_present PROPERTIES FIXTURES_SETUP obc_plugins)
    foreach(dir IN ITEMS "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
        get_property(_obc_tests DIRECTORY ${dir} PROPERTY TESTS)
        foreach(t IN LISTS _obc_tests)
            if(NOT t STREQUAL "obc_plugins_present")
                set_property(TEST ${t} DIRECTORY ${dir} APPEND PROPERTY ENVIRONMENT "OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
                set_property(TEST ${t} DIRECTORY ${dir} APPEND PROPERTY FIXTURES_REQUIRED obc_plugins)
            endif()
        endforeach()
    endforeach()
    obc_add_output_test(tst_renderer_config obcrendererapp)
    target_compile_definitions(tst_renderer_config PRIVATE OBC_RENDERER_EXE="$<TARGET_FILE:obc-renderer>")
    add_dependencies(tst_renderer_config obc-renderer)
    obc_add_split_test(tst_rt_renderer)
    # OBC Control against a real obc-renderer (specs/control/README.md CT§10): OBC-made scenes only.
    add_executable(tst_control_renderer tst_control_renderer.cpp)
    target_link_libraries(tst_control_renderer PRIVATE obccontrol Qt6::Gui Qt6::Test)
    target_compile_definitions(tst_control_renderer PRIVATE OBC_RENDERER_EXE="$<TARGET_FILE:obc-renderer>")
    target_compile_options(tst_control_renderer PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_dependencies(tst_control_renderer obc-renderer)
    add_test(NAME tst_control_renderer COMMAND tst_control_renderer)
    set_tests_properties(tst_control_renderer PROPERTIES TIMEOUT 300 RUN_SERIAL ON
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
    # OBC Control's Transition Logic templates and Playlists on a real obc-renderer (control CT§12, §13.7).
    add_executable(tst_control_tl_renderer tst_control_tl_renderer.cpp)
    target_link_libraries(tst_control_tl_renderer PRIVATE obccontrol Qt6::Test)
    target_compile_definitions(tst_control_tl_renderer PRIVATE OBC_RENDERER_EXE="$<TARGET_FILE:obc-renderer>")
    target_compile_options(tst_control_tl_renderer PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_dependencies(tst_control_tl_renderer obc-renderer)
    add_test(NAME tst_control_tl_renderer COMMAND tst_control_tl_renderer)
    set_tests_properties(tst_control_tl_renderer PROPERTIES TIMEOUT 300 RUN_SERIAL ON
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
    # Transition Logic on a real obc-renderer (plugins/transition-logic.md TL§6.6 item 3): OBC-made
    # scenes only (a master with two Toggle layers, object scenes).
    add_executable(tst_tl_renderer tst_tl_renderer.cpp)
    target_link_libraries(tst_tl_renderer PRIVATE Qt6::Network Qt6::Test)
    target_compile_definitions(tst_tl_renderer PRIVATE OBC_RENDERER_EXE="$<TARGET_FILE:obc-renderer>")
    target_compile_options(tst_tl_renderer PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_dependencies(tst_tl_renderer obc-renderer)
    add_test(NAME tst_tl_renderer COMMAND tst_tl_renderer)
    set_tests_properties(tst_tl_renderer PROPERTIES TIMEOUT 300 RUN_SERIAL ON
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
    # The editor's Transition Logic dock model on a real obc-renderer (TL§4, §6.3): build a master,
    # an object scene, take, the same state again, out.
    add_executable(tst_tl_editor_renderer tst_tl_editor_renderer.cpp)
    target_link_libraries(tst_tl_editor_renderer PRIVATE obccore Qt6::Network Qt6::Test)
    target_compile_definitions(tst_tl_editor_renderer PRIVATE OBC_RENDERER_EXE="$<TARGET_FILE:obc-renderer>")
    target_compile_options(tst_tl_editor_renderer PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_dependencies(tst_tl_editor_renderer obc-renderer)
    add_test(NAME tst_tl_editor_renderer COMMAND tst_tl_editor_renderer)
    set_tests_properties(tst_tl_editor_renderer PROPERTIES TIMEOUT 300 RUN_SERIAL ON
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
endmacro()
# OBC Control's core (specs/control/README.md CT§10): the model and the execution against fake engines.
foreach(t model exec gui template rest web tl playlist)
    add_executable(tst_control_${t} tst_control_${t}.cpp)
    target_link_libraries(tst_control_${t} PRIVATE obccontrol bcfakeengine Qt6::Test)
    target_compile_options(tst_control_${t} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
    add_test(NAME tst_control_${t} COMMAND tst_control_${t})
    set_tests_properties(tst_control_${t} PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()
target_link_libraries(tst_control_gui PRIVATE obccontrolui)
# The web panel serves the program's own icons (notes C4): the test carries them as obc-control does.
target_sources(tst_control_web PRIVATE ${PROJECT_SOURCE_DIR}/resources/control.qrc)
set_target_properties(tst_control_web PROPERTIES AUTORCC ON)
target_compile_definitions(tst_control_gui PRIVATE OBC_VERSION="${PROJECT_VERSION}")
# The Classic Text Editor's tabs (render/text-effects.md TE§9): the editor's real form on the
# native interpreter in process, a private in-memory store, the free DejaVu Sans.
obc_add_test(tst_classic_text_editor obcnativetesting Qt6::Widgets Qt6::Svg)
target_sources(tst_classic_text_editor PRIVATE
    ${PROJECT_SOURCE_DIR}/src/app/props/ClassicTextEditor.cpp ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp
    ${PROJECT_SOURCE_DIR}/src/app/props/EditorForm.cpp ${PROJECT_SOURCE_DIR}/src/app/props/KeyButton.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp
    ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc ${PROJECT_SOURCE_DIR}/resources/renderer.qrc)
target_include_directories(tst_classic_text_editor PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${PROJECT_SOURCE_DIR}/src/app/props)
target_compile_options(tst_classic_text_editor PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_target_properties(tst_classic_text_editor PROPERTIES AUTORCC ON)
set_tests_properties(tst_classic_text_editor PROPERTIES TIMEOUT 300)
# The V4 text editor's rows of milestone M1 (render/text-v4.md TV§10), the same way.
obc_add_test(tst_text_v4_editor obcnativetesting Qt6::Widgets Qt6::Svg)
target_sources(tst_text_v4_editor PRIVATE TextV4TestUtil.h
    ${PROJECT_SOURCE_DIR}/src/app/props/TextV4Editor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/props/ClassicTextEditor.cpp ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp
    ${PROJECT_SOURCE_DIR}/src/app/props/EditorForm.cpp ${PROJECT_SOURCE_DIR}/src/app/props/KeyButton.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp
    ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc ${PROJECT_SOURCE_DIR}/resources/renderer.qrc)
target_include_directories(tst_text_v4_editor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src/app ${PROJECT_SOURCE_DIR}/src/app/props)
target_compile_options(tst_text_v4_editor PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_target_properties(tst_text_v4_editor PROPERTIES AUTORCC ON)
set_tests_properties(tst_text_v4_editor PROPERTIES TIMEOUT 300)
# Classic shader plugins in the editor (specs/ui/scene-tree.md §3.5, plugins/shaders.md PSH§2.5):
# the Plugins panel's Shader tab, drops on the tree, the overlay, replace, undo, delete, the row's
# class icon and the icon's menu.
add_executable(tst_shader_editor tst_shader_editor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/PluginsDock.cpp
    ${PROJECT_SOURCE_DIR}/src/app/docks/PluginOverlay.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/SceneTreeDock.cpp
    ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp ${PROJECT_SOURCE_DIR}/src/app/OverflowRow.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_shader_editor PROPERTIES AUTORCC ON)
target_include_directories(tst_shader_editor PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_shader_editor PRIVATE obccore obchelp obcnativetesting bcfakeengine Qt6::Test Qt6::Widgets Qt6::Svg Qt6::GuiPrivate)
add_test(NAME tst_shader_editor COMMAND tst_shader_editor)
set_tests_properties(tst_shader_editor PROPERTIES TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/obc-shader-editor-xdg;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/obc-shader-editor-xdg;XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/obc-shader-editor-xdg")
# VizScript runtime rules measured in 2026-12 (object-model.md VO§2.2.1, §2.5.1; runtime.md VR§3.2,
# §4.6, §5.3–5.4): bounding boxes, key edits, COMPILE_ALL, geometry callbacks; built-in geometry only.
obc_add_test(tst_script_rules obcnativetesting)
target_compile_options(tst_script_rules PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_script_rules PROPERTIES TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
# Transition Logic on the native interpreter (plugins/transition-logic.md TL§6.6): GOTO_TRIO, the
# push-button channels and keys, the Toggle plugin; OBC-made scenes in a private in-memory store.
obc_add_test(tst_transition_logic obcnative)
target_compile_options(tst_transition_logic PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_transition_logic PROPERTIES TIMEOUT 180)
# The on/off switch of function plugins (plugins/README.md §3.5): own scenes, the repository's plugins.
obc_add_test(tst_plugin_switch obcnative)
target_compile_options(tst_plugin_switch PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_plugin_switch PROPERTIES TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
# The editor side of Transition Logic (plugins/transition-logic.md TL§4, §6.3): the dock's model,
# the stage's push-button keys, the Toggle and ControlObject pages; native backend in process.
add_executable(tst_tl_editor tst_tl_editor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/docks/TransitionLogicDock.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_tl_editor PROPERTIES AUTORCC ON)
target_include_directories(tst_tl_editor PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_tl_editor PRIVATE obccore obcnativetesting Qt6::Test Qt6::Widgets Qt6::Svg)
target_compile_options(tst_tl_editor PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_tl_editor COMMAND tst_tl_editor)
set_tests_properties(tst_tl_editor PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
# The custom plugin pages (the particle, CFX++ / TFX++ and Wave pages): curve strings, the layouts against the loaded
# classes, the curve / envelope / colour ramp editors.
add_executable(tst_plugin_pages tst_plugin_pages.cpp
    ${PROJECT_SOURCE_DIR}/src/app/props/CurveEditors.cpp ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp
    ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_plugin_pages PROPERTIES AUTORCC ON)
target_include_directories(tst_plugin_pages PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_plugin_pages PRIVATE obccore obchelp obcrender Qt6::Test Qt6::Widgets Qt6::Svg Qt6::GuiPrivate)
add_test(NAME tst_plugin_pages COMMAND tst_plugin_pages)
set_tests_properties(tst_plugin_pages PROPERTIES TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")

if(NOT OBC_PRIVATE_TESTS)
    obc_tests_after_plugins()
    return()
endif()

obc_add_test(tst_enginelink)
obc_add_test(tst_models)
obc_add_test(tst_scenesession)
obc_add_test(tst_closesequence)
obc_add_test(tst_ghvectors Qt6::Gui)
obc_add_test(tst_ghclient)
obc_add_test(tst_ghfiles obcghasset)
# OBC Database (specs/db, milestones DB1/DB2): protocol vectors, scenarios,
# storage rules, the kill -9 crash test and the ST§11 performance targets
# against obc-db, and OBC's own client (obcgh) against obc-db.
obc_add_test(tst_db_protocol obcdb)
obc_add_test(tst_db_scenarios obcdb)
obc_add_test(tst_db_storage obcdb)
# DB3 (specs/db README §5 DB3): HTTP API, authentication, web acceptance,
# rights enforcement and tier-C administration, daemon/service integration.
obc_add_test(tst_db_web obcdb)
obc_add_test(tst_db_rights obcdb)
obc_add_test(tst_db_daemon obcdb)
target_compile_definitions(tst_db_daemon PRIVATE OBC_DB_EXE="$<TARGET_FILE:obc-db>" OBC_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_dependencies(tst_db_daemon obc-db)
set_tests_properties(tst_db_daemon PROPERTIES TIMEOUT 180)
# A second obc-db that differs in its version text only: the "update" that
# restartRunsTheFileOnDisk puts in the place of the running server's file.
add_executable(obc-db-restart-probe ${PROJECT_SOURCE_DIR}/src/db/main.cpp)
target_link_libraries(obc-db-restart-probe PRIVATE obcdb)
target_compile_definitions(obc-db-restart-probe PRIVATE OBC_VERSION="0.0.0-restart-probe")
target_compile_definitions(tst_db_daemon PRIVATE OBC_DB_PROBE_EXE="$<TARGET_FILE:obc-db-restart-probe>")
add_dependencies(tst_db_daemon obc-db-restart-probe)
# The web interface in a headless Qt WebEngine (skipped when WebEngine is not installed).
find_package(Qt6 QUIET COMPONENTS WebEngineWidgets)
if(TARGET Qt6::WebEngineWidgets)
    obc_add_test(tst_db_webui obcdb Qt6::WebEngineWidgets)
    set_tests_properties(tst_db_webui PROPERTIES TIMEOUT 240
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu")
endif()
# Font import through the hub store (QUESTIONS "font import") against an in-process obc-db.
obc_add_test(tst_font_import_hub obcdb obcnative)
# The native ARCHIVE IMPORT through the protocol against `obc-db import-via` of the same
# archive, each into its own in-process OBC Database (ST§8.2): the stored result is equal.
obc_add_test(tst_archive_import_hub obcdb obcnative)
set_tests_properties(tst_archive_import_hub PROPERTIES TIMEOUT 300)
# OBC Control's scene picker and database login against an in-process OBC Database
# (specs/control/README.md CT§6); private: the DbTestUtil fixture reads specs/.
obc_add_test(tst_control_picker obcdb obccontrolui)
# Notes C5 (specs/control/README.md, specs/ui/editor-m6.md §2.9): OBC Control projects in the
# editor's Asset View (the real dock) and the handoff to a running / started obc-control,
# against an in-process OBC Database; private like tst_control_picker (the fixture reads specs/).
obc_add_test(tst_control_handoff obcdb obccontrolui Qt6::Widgets Qt6::Svg)
target_sources(tst_control_handoff PRIVATE
    ${PROJECT_SOURCE_DIR}/src/app/docks/AssetViewDock.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_control_handoff PROPERTIES AUTORCC ON)
target_include_directories(tst_control_handoff PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_compile_definitions(tst_control_handoff PRIVATE OBC_CONTROL_EXE="$<TARGET_FILE:obc-control>")
add_dependencies(tst_control_handoff obc-control)
set_tests_properties(tst_control_handoff PROPERTIES TIMEOUT 180)
# DB4 (specs/db README §5 DB4): import-hub (read-only, GIOP trace), .via round
# trip, backup under load + restore + check, trash, web routes, command line.
obc_add_test(tst_db_maint obcdb)
target_compile_definitions(tst_db_maint PRIVATE OBC_DB_EXE="$<TARGET_FILE:obc-db>")
add_dependencies(tst_db_maint obc-db)
set_tests_properties(tst_db_maint PROPERTIES TIMEOUT 300)
obc_add_test(tst_db_crash obcdb)
target_compile_definitions(tst_db_crash PRIVATE OBC_DB_EXE="$<TARGET_FILE:obc-db>")
add_dependencies(tst_db_crash obc-db)
set_tests_properties(tst_db_crash PROPERTIES TIMEOUT 900)
obc_add_test(tst_db_perf obcdb)
target_compile_definitions(tst_db_perf PRIVATE OBC_DB_EXE="$<TARGET_FILE:obc-db>")
add_dependencies(tst_db_perf obc-db)
set_tests_properties(tst_db_perf PROPERTIES TIMEOUT 300)
# DB5 (specs/db README §5 DB5, tray.md): tray state machine and command
# selection with fakes; the real obc-db-tray headless against a test obc-db.
obc_add_test(tst_db_tray obcdb obcdbtraylogic)
target_compile_definitions(tst_db_tray PRIVATE
    OBC_DB_EXE="$<TARGET_FILE:obc-db>" OBC_DB_TRAY_EXE="$<TARGET_FILE:obc-db-tray>")
add_dependencies(tst_db_tray obc-db obc-db-tray obc-db-restart-probe)
target_compile_definitions(tst_db_tray PRIVATE OBC_DB_PROBE_EXE="$<TARGET_FILE:obc-db-restart-probe>")
set_tests_properties(tst_db_tray PROPERTIES TIMEOUT 240)
if(OBC_BUILD_TOOLS)
    obc_add_test(tst_db_client obcdb)
    target_compile_definitions(tst_db_client PRIVATE
        OBC_DB_EXE="$<TARGET_FILE:obc-db>" OBC_OBCGH_EXE="$<TARGET_FILE:obcgh>")
    add_dependencies(tst_db_client obc-db obcgh)
endif()
obc_add_test(tst_properties)
# Real editor widgets on the fake engine: text panel number fields.
obc_add_test(tst_number_typing Qt6::Widgets Qt6::Svg)
target_sources(tst_number_typing PRIVATE
    ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp ${PROJECT_SOURCE_DIR}/src/app/props/EditorForm.cpp
    ${PROJECT_SOURCE_DIR}/src/app/props/KeyButton.cpp ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc ${PROJECT_SOURCE_DIR}/resources/renderer.qrc)
target_include_directories(tst_number_typing PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${PROJECT_SOURCE_DIR}/src/app/props)
set_target_properties(tst_number_typing PROPERTIES AUTORCC ON)
# Live / Clip channels on the editors' image slots (LI§2.1, §2.2).
obc_add_test(tst_live_slots obcnativetesting Qt6::Widgets Qt6::Svg)
target_sources(tst_live_slots PRIVATE
    ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp ${PROJECT_SOURCE_DIR}/src/app/props/KeyButton.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp
    ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc ${PROJECT_SOURCE_DIR}/resources/renderer.qrc)
target_include_directories(tst_live_slots PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${PROJECT_SOURCE_DIR}/src/app/props)
set_target_properties(tst_live_slots PROPERTIES AUTORCC ON)
obc_add_test(tst_plugins)
obc_add_test(tst_animation)
obc_add_test(tst_m6)

# Asset View widgets against the fake hub (compiles the dock and its models).
add_executable(tst_assetview tst_assetview.cpp FakeGhHub.h
    ${PROJECT_SOURCE_DIR}/src/app/docks/AssetViewDock.cpp
    ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/assets/AssetItemsModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/src/app/dialogs/AssetServerDialogs.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_assetview PROPERTIES AUTORCC ON)
target_include_directories(tst_assetview PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_assetview PRIVATE obccore obchelp Qt6::Test Qt6::Widgets Qt6::Svg)
target_compile_definitions(tst_assetview PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs")
add_test(NAME tst_assetview COMMAND tst_assetview)
set_tests_properties(tst_assetview PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The editor's Live input pieces (specs/render/live-inputs.md LI§5): the Configuration
# page and the Media dock against the in-process backend and FakeEngine.
add_executable(tst_live_editor tst_live_editor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/LiveInputsPage.cpp ${PROJECT_SOURCE_DIR}/src/app/m6/CommunicationPage.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/MediaAssetsPanel.cpp ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/ClipControls.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/DatabasePage.cpp ${PROJECT_SOURCE_DIR}/src/app/dialogs/AssetServerDialogs.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_live_editor PROPERTIES AUTORCC ON)
target_include_directories(tst_live_editor PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_live_editor PRIVATE obccore obchelp obcnativetesting bcfakeengine Qt6::Test Qt6::Widgets Qt6::Svg Qt6::GuiPrivate)
add_test(NAME tst_live_editor COMMAND tst_live_editor)
set_tests_properties(tst_live_editor PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The editor's Image channel pieces (specs/render/image-channels.md IC§5): the Plugins panel's
# folder and menu, the Media dock's entry, the Image tab, image drops.
add_executable(tst_image_editor tst_image_editor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/MediaAssetsPanel.cpp ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/ClipControls.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/PluginsDock.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_image_editor PROPERTIES AUTORCC ON)
target_include_directories(tst_image_editor PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_image_editor PRIVATE obccore obchelp obcnativetesting bcfakeengine Qt6::Test Qt6::Widgets Qt6::Svg Qt6::GuiPrivate)
add_test(NAME tst_image_editor COMMAND tst_image_editor)
set_tests_properties(tst_image_editor PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The editor side of the Global Media Assets panel (specs/ui/global-media-assets.md): the
# rows' and image zones' brackets, the Media dock's Background / Foreground entries.
add_executable(tst_m6_gma tst_m6_gma.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/MediaAssetsPanel.cpp ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/ClipControls.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_m6_gma PROPERTIES AUTORCC ON)
target_include_directories(tst_m6_gma PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_m6_gma PRIVATE obccore obchelp obcnativetesting bcfakeengine Qt6::Test Qt6::Widgets Qt6::Svg)
add_test(NAME tst_m6_gma COMMAND tst_m6_gma)
set_tests_properties(tst_m6_gma PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The editor's Clip channel pieces (specs/render/clip-channels.md CL§7): the Configuration
# page, the Media dock's Clip section, the clip root browser, the clip key fields.
add_executable(tst_clip_editor tst_clip_editor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/ClipPlayersPage.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/MediaAssetsPanel.cpp ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/ClipControls.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc)
set_target_properties(tst_clip_editor PROPERTIES AUTORCC ON)
target_include_directories(tst_clip_editor PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tst_clip_editor PRIVATE obccore obchelp obcnativetesting bcfakeengine Qt6::Test Qt6::Widgets Qt6::Svg)
target_compile_definitions(tst_clip_editor PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs")
add_test(NAME tst_clip_editor COMMAND tst_clip_editor)
set_tests_properties(tst_clip_editor PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Asset formats (specs/format/vectors). tst_codec_corpus runs only when
# OBC_CODEC_CORPUS names private sample directories (see README.md).

obc_add_codec_test(tst_codec_elementstream)
obc_add_codec_test(tst_codec_vdb)
obc_add_codec_test(tst_codec_via)
obc_add_codec_test(tst_codec_scene)
obc_add_codec_test(tst_codec_assets obccodecgui Qt6::Gui)
obc_add_codec_test(tst_codec_geometry)
obc_add_codec_test(tst_codec_corpus)
# The FBX writer (specs/protocol/obc-export.md OX§5): binary and ASCII, read back by our reader.
obc_add_codec_test(tst_codec_fbx_write)

# OBC Renderer (specs/render/vectors). tst_render_eval needs no GPU;
# tst_render_probes renders the probe scenes and skips when no QRhi backend
# can be created (see README.md, "OBC Renderer").

obc_add_render_test(tst_render_eval)
obc_add_render_test(tst_render_probes)
obc_add_render_test(tst_render_imagequad)
# The same frames through Vulkan (skipped without a display / Vulkan driver).
add_test(NAME tst_render_probes_vulkan COMMAND tst_render_probes)
set_tests_properties(tst_render_probes_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")

# The R2 lab vectors (specs/render/v4/vectors, milestone R2a): recipes replayed
# through the native interpreter, the R4X §3.1 gate on OpenGL and Vulkan.
obc_add_render_test(tst_render_v4a obcv4probes)
set_tests_properties(tst_render_v4a PROPERTIES TIMEOUT 900)
add_test(NAME tst_render_v4a_vulkan COMMAND tst_render_v4a)
set_tests_properties(tst_render_v4a_vulkan PROPERTIES TIMEOUT 900
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Milestone R2b: the tone-mapping / colour-correction patch tables.
obc_add_render_test(tst_render_v4b obcv4probes)
set_tests_properties(tst_render_v4b PROPERTIES TIMEOUT 300)
add_test(NAME tst_render_v4b_vulkan COMMAND tst_render_v4b)
set_tests_properties(tst_render_v4b_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Milestone R2c: image-based lighting (ibl_def_*, ibl_mirror_*, tex_env*).
obc_add_render_test(tst_render_v4c obcv4probes)
set_tests_properties(tst_render_v4c PROPERTIES TIMEOUT 600)
add_test(NAME tst_render_v4c_vulkan COMMAND tst_render_v4c)
set_tests_properties(tst_render_v4c_vulkan PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Milestone R2d: area lights (area_*, area_spec_*, lights_plane_ar*).
obc_add_render_test(tst_render_v4d obcv4probes)
set_tests_properties(tst_render_v4d PROPERTIES TIMEOUT 600)
add_test(NAME tst_render_v4d_vulkan COMMAND tst_render_v4d)
set_tests_properties(tst_render_v4d_vulkan PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Milestone R2e: SSAO (ssaossr_ao*, AO ratio maps).
obc_add_render_test(tst_render_v4e obcv4probes)
set_tests_properties(tst_render_v4e PROPERTIES TIMEOUT 600)
add_test(NAME tst_render_v4e_vulkan COMMAND tst_render_v4e)
set_tests_properties(tst_render_v4e_vulkan PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Milestone R2f: SSR (ssaossr_ssr*, the floor region).
obc_add_render_test(tst_render_v4f obcv4probes)
set_tests_properties(tst_render_v4f PROPERTIES TIMEOUT 600)
add_test(NAME tst_render_v4f_vulkan COMMAND tst_render_v4f)
set_tests_properties(tst_render_v4f_vulkan PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
add_test(NAME tst_rt_reflections_gl COMMAND tst_rt_reflections)
set_tests_properties(tst_rt_reflections_gl PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=gl")
# Milestone R2g: bloom, light glares, chromatic aberration (pfx2d_*).
obc_add_render_test(tst_render_v4g obcv4probes)
set_tests_properties(tst_render_v4g PROPERTIES TIMEOUT 600)
add_test(NAME tst_render_v4g_vulkan COMMAND tst_render_v4g)
set_tests_properties(tst_render_v4g_vulkan PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")

# Milestone R2m (render/masks.md) and the V4 scene-setting file fields (S§13):
# codec / interpreter round trips, command read-backs, mask render self-checks.
obc_add_render_test(tst_r2m obcv4probes)
add_test(NAME tst_r2m_vulkan COMMAND tst_r2m)
set_tests_properties(tst_r2m_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")

# Milestone R2h part 1 (render/v4/r2h.md R4H): glare / CA / fog / AA / DOF file
# fields and commands, the fog, DOF, MSAA, FXAA and TAA self-checks (R4H§11).
obc_add_render_test(tst_r2h obcv4probes)
add_test(NAME tst_r2h_vulkan COMMAND tst_r2h)
set_tests_properties(tst_r2h_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")

# Batch B4f (specs/plugins/b4f.md PB4F): the global container built-ins as
# native built-ins — commands, the file map, scene clipper planes, the renderer
# self-checks (clipper, window mask, look-at, priority, glow, projector).
obc_add_render_test(tst_b4f obcv4probes)
# Live channels drawn (specs/render/live-inputs.md LI§4): textures, DVEs, no signal.
obc_add_render_test(tst_render_live obcnative)
obc_add_render_test(tst_render_gma obcnative)
add_test(NAME tst_render_live_vulkan COMMAND tst_render_live)
set_tests_properties(tst_render_live_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Live channel sources (specs/render/live-sources.md): FFmpeg decoding, loopback streams.
obc_add_render_test(tst_live_sources obclivein obcnative Qt6::Network)
# Clip channel players (specs/render/clip-players.md): frame-accurate playback of generated clips.
obc_add_test(tst_clip_players obclivein Qt6::Gui)
set_tests_properties(tst_clip_players PROPERTIES TIMEOUT 300)
# Clip channels drawn (specs/render/clip-channels.md CL§5): textures, DVEs, alpha, stage clip keys.
obc_add_render_test(tst_render_clip obcnative obclivein Qt6::Gui)
target_compile_definitions(tst_render_clip PRIVATE OBC_TEST_OUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME tst_b4f_vulkan COMMAND tst_b4f)
set_tests_properties(tst_b4f_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")

# Culling, Expert BACKSIDE / TWOSIDED_LIGHTING, the Roll faces (specs/plugins/roll-expert.md
# PRX§1, §3.5): the winding audit of the geometry plugins and the probe self-checks.
obc_add_render_test(tst_render_culling obcv4probes)
add_test(NAME tst_render_culling_vulkan COMMAND tst_render_culling)
set_tests_properties(tst_render_culling_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")

# Milestone R2h part 2 (render/v4/r2h.md R4H§4, §8–10): shadows, light layers,
# Masking, Texture Slot: file fields, commands and the R4H§11 self-checks.
obc_add_render_test(tst_r2h2 obcv4probes)
add_test(NAME tst_r2h2_vulkan COMMAND tst_r2h2)
set_tests_properties(tst_r2h2_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")

# Batch TS (specs/plugins/ts.md PTS): the Texture Slot built-in — commands
# against the vectors, the 202D storage, the OBC extensions, the blend modes.
obc_add_render_test(tst_ts obcv4probes)
# The Texture Slot editor's model against the native backend (PTS§8.4).
obc_add_test(tst_ts_editor obcnativetesting)

# Milestone R2i (format/asset-data.md §3): geometry import, references,
# read-backs, the custom-geometry draw items and pixels.
obc_add_render_test(tst_r2i obcv4probes)
# FBX scene import (specs/protocol/fbx-import.md): our FBX vectors through the interpreter
# against the decoded scenes of the original, the command replies, and pixels.
obc_add_render_test(tst_fbx_import obcv4probes)
target_compile_definitions(tst_fbx_import PRIVATE OBC_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
set_tests_properties(tst_fbx_import PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/fbx-xdg;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/fbx-xdg;XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/fbx-xdg")
# Milestone R2j (protocol/engine-command-link.md "Thumbnails"): resampling, the
# material previews, the image icon panel, the fallback and the key forms.
obc_add_render_test(tst_r2j obcnative)
obc_add_render_test(tst_im obcnative) # specs/plugins/im.md PIM§7.7
# Batch MT (specs/render/mt.md PMT): V4 material-definition previews against
# thumbnail-vectors/mt/ref (CPU fallback; GPU where a QRhi backend exists),
# cache / refresh, SAVE_AS icon units.
obc_add_render_test(tst_mt obcnative)
add_test(NAME tst_mt_vulkan COMMAND tst_mt)
set_tests_properties(tst_mt_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
add_test(NAME tst_r2i_vulkan COMMAND tst_r2i)
set_tests_properties(tst_r2i_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")

# OBC Renderer plugins (specs/plugins/vectors). tst_render_plugins needs no GPU;
# tst_render_plugin_frames skips without a QRhi backend (README.md, "Plugins").
obc_add_render_test(tst_render_plugins)
obc_add_render_test(tst_render_plugin_frames)
# SoftMask against the V3 measurements of 2026-12-15 (plugins/shaders.md PSH§2, vectors/numeric/
# softmask.json): the 89 cases' alpha grids and ramps, screen space, tracking, commands, the
# stored order; with OBC_SOFTMASK_USER_DB also the user's stored scenes (read only).
find_package(Qt6 REQUIRED COMPONENTS Sql)
obc_add_render_test(tst_softmask_vectors obcnative Qt6::Sql)
target_sources(tst_softmask_vectors PRIVATE SoftMaskTestUtil.h)
target_include_directories(tst_softmask_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
set_tests_properties(tst_softmask_vectors PROPERTIES TIMEOUT 600)
# Mask Source / Mask Target and Masking against the measurements of 2026-12-16 (render/masks.md
# RK§1, §7, vectors/numeric/masks.json): the 308 probed cases, coverage, edge sweeps, alpha
# thresholds, the Masking table; with OBC_MASKS_USER_DB also the user's stored scenes (read only).
obc_add_render_test(tst_masks_vectors obcnative Qt6::Sql)
target_sources(tst_masks_vectors PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_masks_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
set_tests_properties(tst_masks_vectors PROPERTIES TIMEOUT 600)
add_test(NAME tst_masks_vectors_vulkan COMMAND tst_masks_vectors)
set_tests_properties(tst_masks_vectors_vulkan PROPERTIES TIMEOUT 600 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# Window Mask against the measurements of 2026-12-16 (plugins/window-mask.md PWM, vectors/numeric/
# window_mask.json): the 438 cases with their probes and rectangles, the tracked boxes, the stored
# floats of the V3 write-back, the 73 command replies; with OBC_WM_USER_DB also the stored scenes
# of a store that use a Window Mask (read only).
obc_add_render_test(tst_window_mask_vectors obcnative Qt6::Sql)
target_sources(tst_window_mask_vectors PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_window_mask_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
set_tests_properties(tst_window_mask_vectors PROPERTIES TIMEOUT 900)
add_test(NAME tst_window_mask_vectors_vulkan COMMAND tst_window_mask_vectors)
set_tests_properties(tst_window_mask_vectors_vulkan PROPERTIES TIMEOUT 900 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# TextBG PARENT against the measurements of 2026-12-16 (plugins/text-functions.md PTX§3.1 step 6,
# vectors/numeric/textbg_parent.json): the recipes replayed, the background against `stored`.
obc_add_render_test(tst_textbg_parent_vectors obcnative)
target_sources(tst_textbg_parent_vectors PRIVATE SoftMaskTestUtil.h)
target_include_directories(tst_textbg_parent_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# TextBG with the background's own SCALING / CENTER and the panel's SHOW flags against the
# measurements of 2026-12-18 (plugins/text-functions.md PTX§3.2 checklist 6,
# vectors/numeric/textbg_own_transform.json).
obc_add_render_test(tst_textbg_own_transform_vectors obcnative)
target_sources(tst_textbg_own_transform_vectors PRIVATE SoftMaskTestUtil.h)
target_include_directories(tst_textbg_own_transform_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# The classic text's vertical box with a store font, the drop-shadow union and the TextBG
# values a Viz 3.14 scene stores (render/text.md RX§1.5.7, vectors/numeric/classic_text_vbox.json).
obc_add_render_test(tst_classic_text_vbox_vectors obcnative)
target_sources(tst_classic_text_vbox_vectors PRIVATE SoftMaskTestUtil.h)
target_include_directories(tst_classic_text_vbox_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# The Noggi crop against the measurements of 2026-12-16 (render/geometry-plugins.md RP§1.1 step 5).
obc_add_render_test(tst_noggi_crop_vectors obcnative)
target_sources(tst_noggi_crop_vectors PRIVATE NoggiCropTestUtil.h MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_noggi_crop_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# A Noggi with width or height 0 against the measurements of 2026-12-18 (render/geometry-plugins.md
# RP§1.2, vectors/numeric/noggi_zero_size.json).
obc_add_render_test(tst_noggi_zero_size_vectors obcnative)
target_sources(tst_noggi_zero_size_vectors PRIVATE NoggiZeroSizeTestUtil.h NoggiCropTestUtil.h MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_noggi_zero_size_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Expert render modes against the measurements of 2026-12-18 (render/expert-blending.md XB§6 step
# 10, vectors/numeric/expert_blending.json); also through Vulkan.
obc_add_render_test(tst_expert_blending_vectors obcnative)
target_sources(tst_expert_blending_vectors PRIVATE ExpertBlendTestUtil.h MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_expert_blending_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tst_expert_blending_vectors_vulkan COMMAND tst_expert_blending_vectors)
set_tests_properties(tst_expert_blending_vectors_vulkan PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# The scene depth function against the measurements of 2026-12-18 (render/scene-graph.md RG§2.2,
# vectors/numeric/depth_function.json).
obc_add_render_test(tst_depth_function_vectors obcnative)
target_sources(tst_depth_function_vectors PRIVATE ExpertBlendTestUtil.h MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_depth_function_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Scene background, render sequence and camera aspect against the measurements of 2026-12-16
# (render/render-sequence.md RQ§4 step 9).
obc_add_render_test(tst_render_sequence_vectors obcnative)
target_sources(tst_render_sequence_vectors PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_render_sequence_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Classic texture mappings and environments against the measurements of 2026-12-16/17
# (render/textures.md RT§2.7 item 5).
obc_add_render_test(tst_texture_mapping_env_vectors obcnative)
target_sources(tst_texture_mapping_env_vectors PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_texture_mapping_env_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Alpha, luminance and luminance-alpha images against the measurements of 2026-12-17
# (render/textures.md RT§2.5.1).
obc_add_render_test(tst_image_formats_vectors obcnative)
target_sources(tst_image_formats_vectors PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_image_formats_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Dynamic texture against the measurements of 2026-12-17 (render/dynamic-texture.md DT§5 item 5).
obc_add_render_test(tst_dynamic_texture_vectors obcnative)
target_sources(tst_dynamic_texture_vectors PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_dynamic_texture_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Materials inside merged / referenced geometry (render/materials-lighting.md ML§5a.1).
obc_add_render_test(tst_merged_materials_vectors obcnative)
target_sources(tst_merged_materials_vectors PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_merged_materials_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# Classic multitexturing against the measurements of 2026-12-18 (render/multitexture.md MTX,
# vectors/numeric/multitexture.json): every V3 case within 1 LSB, the stored fields, GET / SET.
obc_add_render_test(tst_multitexture_vectors obcnative)
target_sources(tst_multitexture_vectors PRIVATE MaskTestUtil.h SoftMaskTestUtil.h)
target_include_directories(tst_multitexture_vectors PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
# FilterColorBalance and FilterBlur against the V3 measurements of 2026-12-16 (PSH§1, PB4G§2.1,
# vectors/numeric/filtercolorbalance.json, filterblur.json): every measured case; with
# OBC_FILTER_USER_DB also the user's stored scenes that use them (read only).
foreach(t tst_filtercolorbalance_vectors tst_filterblur_vectors)
    obc_add_render_test(${t} obcnative Qt6::Sql)
    target_sources(${t} PRIVATE ShaderFilterTestUtil.h SoftMaskTestUtil.h ShaderFilterVectorsUtil.h)
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
    set_tests_properties(${t} PROPERTIES TIMEOUT 600)
endforeach()

# Native backend (specs/native): the differential harness and its offline corpus run.
add_library(obcnativediff STATIC NativeScriptRunner.cpp NativeScriptRunner.h BlobCompare.cpp BlobCompare.h)
target_link_libraries(obcnativediff PUBLIC obcnativetesting Qt6::Core)
target_include_directories(obcnativediff PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(obcnativediff PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
obc_add_test(tst_native_corpus obcnativediff obcghasset)
target_compile_options(tst_native_corpus PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
obc_add_test(tst_native_backend obcnativetesting Qt6::Gui)
target_compile_options(tst_native_backend PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
# Live video inputs, scene side (specs/render/live-inputs.md): transcripts, records, holders.
obc_add_test(tst_native_live obcnativetesting Qt6::Gui)
target_compile_options(tst_native_live PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
# Clip channels, scene side (specs/render/clip-channels.md): transcripts, records, stage keys.
obc_add_test(tst_native_gma obcnativetesting Qt6::Gui)
target_compile_options(tst_native_gma PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_native_gma PROPERTIES TIMEOUT 300)

# GFX channels (specs/render/gfx-channels.md): probe logs, records, references, cycles, pictures.
obc_add_test(tst_native_gfx obcnativetesting Qt6::Gui)
target_compile_options(tst_native_gfx PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_native_gfx PROPERTIES TIMEOUT 300)

# Image channels (specs/render/image-channels.md): the transcript, the 18D1 round trip, the view path, the DVE drawn.
obc_add_test(tst_native_image obcnativetesting obcrender Qt6::Gui)
target_compile_options(tst_native_image PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_native_image PROPERTIES TIMEOUT 300)

obc_add_test(tst_native_clip obcnativetesting Qt6::Gui)
target_compile_options(tst_native_clip PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_native_clip PROPERTIES TIMEOUT 300)

# The backend interface: selection, capabilities, the Viz adapter, gaps G2/G8/G10.
add_executable(tst_backend tst_backend.cpp
    ${PROJECT_SOURCE_DIR}/src/app/BackendSelection.cpp
    ${PROJECT_SOURCE_DIR}/src/app/EngineBackend.cpp ${PROJECT_SOURCE_DIR}/src/app/RemoteFiles.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ProcessLauncher.cpp
    ${PROJECT_SOURCE_DIR}/src/app/EngineSelection.cpp
    ${PROJECT_SOURCE_DIR}/src/platform/EngineHost.h)
target_include_directories(tst_backend PRIVATE ${PROJECT_SOURCE_DIR}/src/app ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tst_backend PRIVATE obccore obcnativetesting obcviewclient bcfakeengine Qt6::Test Qt6::Widgets)
target_compile_definitions(tst_backend PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_options(tst_backend PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_backend COMMAND tst_backend)
set_tests_properties(tst_backend PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_executable(obcnative-cli obcnative_cli.cpp)
target_link_libraries(obcnative-cli PRIVATE obcnativetesting)
target_compile_options(obcnative-cli PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

# The native view (specs/native/view.md NV§6): fidelity against the offscreen
# renderer, incremental deltas, overlays. Headless (offscreen texture target).
add_executable(tst_native_view tst_native_view.cpp)
target_link_libraries(tst_native_view PRIVATE obcnativeview Qt6::Test Qt6::Widgets)
target_compile_definitions(tst_native_view PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs")
target_compile_options(tst_native_view PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_native_view COMMAND tst_native_view)
set_tests_properties(tst_native_view PROPERTIES TIMEOUT 600 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# 2DRibbon in the editor view (specs/plugins/2dribbon.md PRB§7, §8): the control-point overlay
# and the Interactive Mode's gestures, through the interpreter, its view host and the view controller.
add_executable(tst_ribbon_view tst_ribbon_view.cpp)
target_link_libraries(tst_ribbon_view PRIVATE obcnativeview obcnative Qt6::Test Qt6::Widgets)
target_compile_options(tst_ribbon_view PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_test(NAME tst_ribbon_view COMMAND tst_ribbon_view)
set_tests_properties(tst_ribbon_view PROPERTIES TIMEOUT 600 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# VizScript (specs/script): the probe and case corpora through the native
# backend (gates A2–A6), the persistence round trip (A7), the census replay
# (A8, skipped without the private samples), unit tests per area (A17).
obc_add_test(tst_script_probes obcnativetesting)
target_compile_options(tst_script_probes PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
obc_add_test(tst_script_cases obcnativediff obcghasset)
target_compile_definitions(tst_script_cases PRIVATE OBC_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(tst_script_cases PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
# SG: the script-defined GUI probes (specs/script/sg.md VSG§6.2 items 19, 20).
obc_add_test(tst_script_sg obcnativediff obcghasset)
target_compile_options(tst_script_sg PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
# A17: the obcscript unit tests (no engine, no hub).
foreach(t parser checker vm)
    obc_add_test(tst_script_${t} obcscript)
    target_compile_options(tst_script_${t} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
endforeach()
# The tree interpreter (the bytecode's reference, runtime.md VR§8.1) on the same corpora.
add_test(NAME tst_script_vm_tree COMMAND tst_script_vm)
add_test(NAME tst_script_probes_tree COMMAND tst_script_probes)
set_tests_properties(tst_script_vm_tree tst_script_probes_tree PROPERTIES TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_SCRIPT_TREE=1")
obc_add_test(tst_script_objects obcnativetesting Qt6::Network)
target_compile_options(tst_script_objects PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
obc_add_test(tst_script_census obcnativetesting)
target_compile_options(tst_script_census PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_script_census PROPERTIES TIMEOUT 900)
# The measurements of 2026-12-17 (script/vectors/measured): boxes, keyframes, re-evaluation,
# COMPILE_ALL, geometry callbacks, replayed through the native interpreter.
obc_add_test(tst_script_measured_vectors obcnative Qt6::Gui)
target_compile_options(tst_script_measured_vectors PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_tests_properties(tst_script_measured_vectors PROPERTIES TIMEOUT 300)

# Video output O1 (specs/output/testing.md OX§2, §4): the 6100 framing with a
# stub executor, the program clock, the program frame against OffscreenRenderer,
# the phase-1 command rows and the o01–o06 scripts against the real interpreter
# and program channel (headless), the window output (offscreen composite here;
# a real swapchain under a private virtual KWin when kwin_wayland exists).
obc_add_output_test(tst_server_framing obcserver)
obc_add_output_test(tst_program_offscreen obcprogram obcnativeview)
obc_add_output_test(tst_server_commands obcprogram obcnativediff)
obc_add_output_test(tst_server_concurrency obcprogram)
# GFX channels in the program frame (render/gfx-channels.md GFX§6, §8.2.5): equality with the scene
# on air, and the OBC_GFX_BENCH measurement.
obc_add_output_test(tst_gfx_render obcprogram)
obc_add_output_test(tst_window_output obcoutput obcnativeview)
# O5 (specs/output/o5.md §11.1): SHM ports, UDP commands, feedback, previews, sessions.
obc_add_output_test(tst_o5 obcprogram obcnativediff)
set_tests_properties(tst_o5 PROPERTIES RUN_SERIAL ON)
# O4 (outputs.md OO§5): the SRT / RTMP stream outputs, loopbacks on 127.0.0.1 (skips without FFmpeg, libsrt or an encoder).
obc_add_output_test(tst_o4_streams obcoutput obcnativeview)
target_sources(tst_o4_streams PRIVATE OutputReference.cpp OutputReference.h)
set_tests_properties(tst_o4_streams PROPERTIES RUN_SERIAL ON SKIP_REGULAR_EXPRESSION "SKIP: ")
# The NV12 pass and an SRT loopback on the Vulkan backend (a private virtual KWin; no window is opened).
if(NOT WIN32) # a private virtual KWin
add_test(NAME tst_o4_streams_vulkan COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/run-in-virtual-kwin.sh $<TARGET_FILE:tst_o4_streams> nv12BitExact srtCaller)
set_tests_properties(tst_o4_streams_vulkan PROPERTIES TIMEOUT 300 RUN_SERIAL ON SKIP_REGULAR_EXPRESSION "SKIP: ")
endif()
# The same window test with a real swapchain, in a private virtual KWin (skipped without kwin_wayland).
if(NOT WIN32)
add_test(NAME tst_window_output_virtual COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/run-in-virtual-kwin.sh $<TARGET_FILE:tst_window_output>)
set_tests_properties(tst_window_output_virtual PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP: ")
endif()
# Frame-drop and latency gates: not next to other GPU tests (ctest -j).
set_tests_properties(tst_server_commands tst_server_concurrency tst_program_offscreen tst_gfx_render PROPERTIES RUN_SERIAL ON)

obc_tests_after_plugins()

# The editor / renderer split, S1 (specs/native/split/migration.md SM§4.4):
# the GUI channel 6999 and the binary channel 6998 of a spawned obc-renderer,
# and the differential corpus over the wire through EngineBackend (SA1–SA6).
obc_add_split_test(tst_gui_channel)
obc_add_split_test(tst_binary_channel)
obc_add_split_test(tst_post_job) # specs/output/post.md PR§7
obc_add_split_test(tst_gfx_ports obcprogram) # render/gfx-channels.md GFX§10.7, §10.8: the GFX ports and the Communication rows # render/v4/rt-reflections.md RTR§1: the setting and the capability tokens
obc_add_split_test(tst_split_corpus obcnativediff obcghasset)
# S2 (SM§4.4): the process lifecycle (SA7–SA11) and the console core (SC§3, §6).
obc_add_split_test(tst_lifecycle)
# SL§8: the editor's login handed to its offline-spawned renderer later (the login pipe).
obc_add_split_test(tst_hub_late_login obcdb)
# S3 (SM§4.4): the cross-process view (SA14, SA16–SA18); the windowed parts in a private
# virtual KWin, as a native Wayland client and as an X11 client of its Xwayland.
obc_add_split_test(tst_view_split obcnativeview obcnativetesting)
target_sources(tst_view_split PRIVATE ${PROJECT_SOURCE_DIR}/src/app/dialogs/SnapshotDialog.cpp)
target_link_libraries(tst_view_split PRIVATE obchelp)
target_include_directories(tst_view_split PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
if(NOT WIN32)
foreach(variant wayland x11)
    if(variant STREQUAL "wayland")
        set(runner ${CMAKE_CURRENT_SOURCE_DIR}/run-in-virtual-kwin.sh)
    else()
        set(runner ${CMAKE_CURRENT_SOURCE_DIR}/run-in-virtual-kwin-x11.sh)
    endif()
    add_test(NAME tst_view_split_${variant} COMMAND ${runner} $<TARGET_FILE:tst_view_split> handshakeAndBinding grabsMatchInProcess interactionParity transportsPresentTheSamePicture keyPreview snapshotGrab severalViewsAndResize)
    set_tests_properties(tst_view_split_${variant} PROPERTIES TIMEOUT 600 RUN_SERIAL ON
        ENVIRONMENT "OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
endforeach()
endif()
# S4 (SA20–SA23): On Air over the wire, the editor's On Air page (obc-editor --onair-selftest),
# quit / crash on air, the console under a command flood, the program budget with an editor.
obc_add_split_test(tst_onair_split obccodec)
target_compile_definitions(tst_onair_split PRIVATE OBC_EDITOR_EXE="$<TARGET_FILE:obc-editor>")
add_dependencies(tst_onair_split obc-editor)
set_tests_properties(tst_onair_split PROPERTIES TIMEOUT 1200)
if(NOT WIN32)
add_test(NAME tst_onair_split_wayland COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/run-in-virtual-kwin.sh $<TARGET_FILE:tst_onair_split> quitAndKeepOnAir editorCrashOnAir)
set_tests_properties(tst_onair_split_wayland PROPERTIES TIMEOUT 600 RUN_SERIAL ON SKIP_REGULAR_EXPRESSION "SKIP: "
    ENVIRONMENT "OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
endif()

# S5 (SA2, SA24): the editor has one engine path and links no renderer-side code.
# obc_editor_links checks the link closure written at configure time; the negative
# run on obc-renderer's closure proves the check finds a violation.
add_test(NAME obc_editor_links COMMAND ${CMAKE_COMMAND} -DCLOSURE=${CMAKE_BINARY_DIR}/link-graph/obc-editor.txt
         "-DFORBIDDEN=${OBC_EDITOR_FORBIDDEN_LINKS}" -DNAME=obc-editor -P ${PROJECT_SOURCE_DIR}/cmake/CheckLinks.cmake)
add_test(NAME obc_editor_links_detects COMMAND ${CMAKE_COMMAND} -DCLOSURE=${CMAKE_BINARY_DIR}/link-graph/obc-renderer.txt
         "-DFORBIDDEN=${OBC_EDITOR_FORBIDDEN_LINKS}" -DNAME=obc-renderer -P ${PROJECT_SOURCE_DIR}/cmake/CheckLinks.cmake)
set_tests_properties(obc_editor_links_detects PROPERTIES WILL_FAIL ON)
add_test(NAME obc_editor_single_path COMMAND ${CMAKE_COMMAND} -DSRC=${PROJECT_SOURCE_DIR}/src -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckSinglePath.cmake)
# S5 (SA25, SA26): `--backend native` = a local obc-renderer; the OBC Renderer Preview
# dock on a second link to a private renderer.
obc_add_split_test(tst_editor_split obccodec bcfakeengine Qt6::Svg)
target_sources(tst_editor_split PRIVATE
    ${PROJECT_SOURCE_DIR}/src/app/EngineController.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/PreviewDock.cpp
    ${PROJECT_SOURCE_DIR}/src/app/SceneLoadBusy.cpp ${PROJECT_SOURCE_DIR}/src/app/m6/OutputFormatsPage.cpp ${PROJECT_SOURCE_DIR}/src/app/m6/VideoOutputPage.cpp
    ${PROJECT_SOURCE_DIR}/src/app/Widgets.cpp ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/m6/MediaAssetsPanel.cpp ${PROJECT_SOURCE_DIR}/src/app/props/PropWidgets.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/TreeIcons.cpp ${PROJECT_SOURCE_DIR}/src/app/m6/ClipControls.cpp
    ${PROJECT_SOURCE_DIR}/src/app/assets/ServerTreeModel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/docks/SceneTreeDock.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/PluginOverlay.cpp ${PROJECT_SOURCE_DIR}/src/app/docks/PluginsDock.cpp
    ${PROJECT_SOURCE_DIR}/src/app/OverflowRow.cpp)
target_link_libraries(tst_editor_split PRIVATE obchelp Qt6::GuiPrivate)
target_compile_definitions(tst_editor_split PRIVATE OBC_EDITOR_EXE="$<TARGET_FILE:obc-editor>")
add_dependencies(tst_editor_split obc-editor)
if(NOT WIN32)
# The Media panel's DVE in the renderer's view surface (Vulkan, a private virtual compositor).
add_test(NAME tst_editor_split_wayland COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/run-in-virtual-kwin.sh $<TARGET_FILE:tst_editor_split> dveTransformationInTheView)
set_tests_properties(tst_editor_split_wayland PROPERTIES TIMEOUT 300 RUN_SERIAL ON SKIP_REGULAR_EXPRESSION "SKIP: "
    ENVIRONMENT "OBC_TEST_RENDERER_PLATFORM=wayland;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
endif()
# S6 (SA27, SA28): remote renderers — gui.allow, the TCP view port and the encoded view
# stream (SV§9) measured against the local shm view, the 6998 file transfer for imports
# and archives (SP-Q8), the console mirror (SC§8), the no-licensing source check.
obc_add_split_test(tst_s6_remote obccodec)
set_tests_properties(tst_s6_remote PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: built without FFmpeg")
if(NOT WIN32)
add_test(NAME tst_s6_remote_wayland COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/run-in-virtual-kwin.sh $<TARGET_FILE:tst_s6_remote> presentsEncodedFrames)
set_tests_properties(tst_s6_remote_wayland PROPERTIES TIMEOUT 300 RUN_SERIAL ON SKIP_REGULAR_EXPRESSION "SKIP: "
    ENVIRONMENT "OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
endif()
obc_add_render_test(tst_r2k obcnative)
# Font import (QUESTIONS "font import"): classic FONT IMPORT, the import task duplicate status,
# the font library, the Import panel FONT jobs and the Font Management model (native backend).
obc_add_render_test(tst_font_import obcnative obcnativetesting obccore)
# Text fixes (specs/render/text-fix.md): V4 alignment / colour keys, classic 0557 and font slot.
obc_add_render_test(tst_text_fix obcnative)
# Classic text effects (specs/render/text-effects.md): stored fields and commands (the 70 vector
# cases), texture text, drop shadow.
obc_add_render_test(tst_text_effects obcnative)
target_sources(tst_text_effects PRIVATE TextEffectsTestUtil.h)
target_include_directories(tst_text_effects PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Qt6 REQUIRED COMPONENTS Sql) # the read-only store check (tools/obcrender/StoreAssets.h)
obc_add_render_test(tst_text_effects_render obcnative Qt6::Sql)
target_sources(tst_text_effects_render PRIVATE TextEffectsTestUtil.h)
target_include_directories(tst_text_effects_render PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tools/obcrender)
# V4 text M1 against the vectors of specs/render/text-v4.md and, read-only, the user's store
# (skipped without it): byte-exact texts and intact link lists through a load and a save.
obc_add_render_test(tst_text_v4_private obcnative Qt6::Sql)
target_sources(tst_text_v4_private PRIVATE TextV4TestUtil.h)
target_include_directories(tst_text_v4_private PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tools/obcrender)
set_tests_properties(tst_text_v4_private PROPERTIES TIMEOUT 900)
# The same frames through Vulkan (skipped without a display / Vulkan driver).
add_test(NAME tst_text_effects_render_vulkan COMMAND tst_text_effects_render)
set_tests_properties(tst_text_effects_render_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
obc_add_render_test(tst_screen_transform obcnative)
# IMAGE EXPORT (specs/protocol/image-export.md): the encoders and the command.
obc_add_render_test(tst_image_export obcnative)
# Merge / split of containers and merged geometry assets (specs/protocol/merge-split-geometry.md).
obc_add_render_test(tst_merge_split obcnative)
add_test(NAME tst_merge_split_vulkan COMMAND tst_merge_split)
set_tests_properties(tst_merge_split_vulkan PROPERTIES TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_RHI=vulkan")
# OBC export (specs/protocol/obc-export.md): GEOM OBC_EXPORT (OBJ / MTL) and SCENE OBC_EXPORT
# (FBX 7.4) on the interpreter, round trips through our own importers.
obc_add_render_test(tst_obc_export obcnative)
set_tests_properties(tst_obc_export PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OBC_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/obc-export-xdg;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/obc-export-xdg;XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/obc-export-xdg")


# Every test gets its own settings folder (XDG_CONFIG_HOME, which OBC follows on every platform),
# emptied when a run starts. A shared one let a test that stopped half way (after
# RENDERENGINE_VERSION SET V3, before setting V4 back) change the defaults of every later test.
# Tests that name their own folder keep it.
set(OBC_TEST_CONFIG_ROOT "${CMAKE_BINARY_DIR}/test-config")
add_test(NAME obc_test_config_reset COMMAND ${CMAKE_COMMAND} -E rm -rf "${OBC_TEST_CONFIG_ROOT}")
set_tests_properties(obc_test_config_reset PROPERTIES FIXTURES_SETUP obc_test_config)
foreach(dir IN ITEMS "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
    get_property(_obc_tests DIRECTORY ${dir} PROPERTY TESTS)
    foreach(t IN LISTS _obc_tests)
        if(t STREQUAL "obc_test_config_reset")
            continue()
        endif()
        get_property(_obc_env TEST ${t} DIRECTORY ${dir} PROPERTY ENVIRONMENT)
        if(NOT _obc_env MATCHES "XDG_CONFIG_HOME=")
            set_property(TEST ${t} DIRECTORY ${dir} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                         "XDG_CONFIG_HOME=set:${OBC_TEST_CONFIG_ROOT}/${t}")
        endif()
        set_property(TEST ${t} DIRECTORY ${dir} APPEND PROPERTY FIXTURES_REQUIRED obc_test_config)
    endforeach()
endforeach()
