# --- obcrender: the OBC Renderer (Qt Gui + QRhi, no widgets) -----------------
# Scene evaluation (GPU-free) on top of obccodec, and the offscreen QRhi
# renderer with its GLSL shaders compiled by qsb (specs/render/).
find_package(Qt6 REQUIRED COMPONENTS Gui GuiPrivate ShaderTools)

add_library(obcrender STATIC
    RenderMath.cpp      RenderMath.h
    Camera.cpp          Camera.h
    ScreenTransform.cpp ScreenTransform.h
    Animation.cpp       Animation.h
    Geometry.cpp        Geometry.h
    Extrusion.cpp       Extrusion.h
    CustomGeometry.cpp  CustomGeometry.h
    Font.cpp            Font.h
    Bidi.cpp            Bidi.h
    TextGeometry.cpp    TextGeometry.h
    SharpText.cpp       SharpText.h
    OffscreenText.cpp   OffscreenText.h
    TextTexture.cpp     TextTexture.h
    AssetLibrary.cpp    AssetLibrary.h
    Plugin.cpp          Plugin.h
    HostServices.cpp    HostServices.h
    LiveScene.cpp       LiveScene.h
    DataFieldTable.cpp  DataFieldTable.h
    PathAnimation.cpp   PathAnimation.h
    SceneEvaluator.cpp  SceneEvaluator.h
    V4Settings.cpp      V4Settings.h
    Shading.cpp         Shading.h
    Environment.cpp     Environment.h
    Ltc.cpp             Ltc.h
    Renderer.cpp        Renderer.h
    LiveInputs.cpp      LiveInputs.h
    LivePass.cpp        LivePass.h LiveDve.h
    GfxPass.cpp         GfxPass.h
    PostPass.cpp        PostPass.h
    RtDevice.cpp        RtDevice.h
    DmabufImage.cpp DmabufImage.h ReflectionsEngine.h
    RtReflections.cpp   RtReflections.h
    Shadows.cpp         Shadows.h
    ImageDiff.cpp       ImageDiff.h
    ImageExport.cpp     ImageExport.h
    MaterialPreview.cpp MaterialPreview.h
    ProbeSet.cpp        ProbeSet.h
    PluginProbes.cpp    PluginProbes.h
)
target_include_directories(obcrender PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcrender PUBLIC obccodec obccodecgui obcpluginhost Qt6::Gui PRIVATE Qt6::GuiPrivate)

# Fonts (R2k, Font.cpp): FreeType reads the TTF/OTF files of the hub's font
# assets; fontconfig finds system stand-ins. Without FreeType, QRawFont.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(OBC_FREETYPE QUIET IMPORTED_TARGET freetype2)
    pkg_check_modules(OBC_FONTCONFIG QUIET IMPORTED_TARGET fontconfig)
endif()
if(OBC_FREETYPE_FOUND)
    target_link_libraries(obcrender PRIVATE PkgConfig::OBC_FREETYPE)
    target_compile_definitions(obcrender PRIVATE OBC_HAVE_FREETYPE=1)
    if(OBC_FONTCONFIG_FOUND)
        target_link_libraries(obcrender PRIVATE PkgConfig::OBC_FONTCONFIG)
        target_compile_definitions(obcrender PRIVATE OBC_HAVE_FONTCONFIG=1)
    endif()
else()
    message(STATUS "obcrender: FreeType not found, fonts are read with QRawFont")
endif()

# OpenType shaping of V4 text (specs/render/text-v4.md TV§4.3, §5.1): HarfBuzz shapes from the
# font file's bytes (its own OpenType functions, no FreeType binding). Without it — the option
# off, or the library not found — V4 text is laid out by advances and the `kern` table without
# ligatures and reported approximate. Only obcrender links it (the editor asks the renderer).
option(OBC_TEXT_SHAPING "Shape V4 text with HarfBuzz (GPOS kerning, ligatures, marks)" ON)
set(OBC_HAVE_HARFBUZZ OFF)
if(OBC_TEXT_SHAPING)
    if(PkgConfig_FOUND)
        pkg_check_modules(OBC_HARFBUZZ QUIET IMPORTED_TARGET harfbuzz)
    endif()
    if(OBC_HARFBUZZ_FOUND)
        target_link_libraries(obcrender PRIVATE PkgConfig::OBC_HARFBUZZ)
        set(OBC_HAVE_HARFBUZZ ON)
        message(STATUS "obcrender: V4 text shaping with HarfBuzz ${OBC_HARFBUZZ_VERSION}")
    else()
        # A HarfBuzz built with CMake installs a package config instead of (or besides) the .pc file.
        find_package(harfbuzz CONFIG QUIET)
        if(TARGET harfbuzz::harfbuzz)
            target_link_libraries(obcrender PRIVATE harfbuzz::harfbuzz)
            set(OBC_HAVE_HARFBUZZ ON)
            message(STATUS "obcrender: V4 text shaping with HarfBuzz ${harfbuzz_VERSION} (CMake package)")
        endif()
    endif()
    if(NOT OBC_HAVE_HARFBUZZ)
        message(STATUS "obcrender: HarfBuzz not found: V4 text without OpenType shaping (no GPOS kerning, no ligatures; reported approximate)")
    endif()
else()
    message(STATUS "obcrender: OBC_TEXT_SHAPING is off: V4 text without OpenType shaping (no GPOS kerning, no ligatures; reported approximate)")
endif()
if(OBC_HAVE_HARFBUZZ)
    target_compile_definitions(obcrender PRIVATE OBC_HAVE_HARFBUZZ=1)
endif()

# GLSL 440 sources → .qsb with SPIR-V, GLSL (GL 2.1 / 3.2 / 3.3, GLES 3.0), HLSL and
# MSL variants, so the same shaders serve Vulkan, OpenGL, D3D and Metal.
qt_add_shaders(obcrender "obcrender_shaders"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    FILES
        shaders/scene.vert
        shaders/scene.frag
        shaders/prepass.frag
        shaders/shadow.vert
        shaders/shadow.frag
        shaders/mask.frag
)
# The V4 output pass (R4T§7) indexes the encode table with the half-float bits
# (packHalf2x16, integer ops): GLSL 3.30 / ES 3.00 and newer only.
# The SSAO passes (R4P§1) address the pre-pass with texelFetch: likewise.
qt_add_shaders(obcrender "obcrender_output_shaders"
    PREFIX "/obcrender"
    GLSL "330,300es"
    HLSL 50
    MSL 12
    FILES
        shaders/output.vert
        shaders/output.frag
        shaders/envbg.vert
        shaders/envbg.frag
        shaders/ssao.frag
        shaders/ssaoblur.frag
        shaders/ssr.frag
        shaders/ssrblur.frag
        shaders/ssrtemporal.frag
        shaders/bloomdown.frag
        shaders/bloomup.frag
        shaders/glare.frag
        shaders/ca.frag
        shaders/taa.frag
        shaders/dof.frag
        shaders/fxaa.frag
        shaders/dve.vert
        shaders/dve.frag
        shaders/gfxconvert.vert
        shaders/gfxconvert.frag
)
# The TRIANGLE resolve (R4H§7) reads the multisample colour (sampler2DMS):
# GLSL 3.30 only (ES 3.00 has no multisample textures).
qt_add_shaders(obcrender "obcrender_resolve_shaders"
    PREFIX "/obcrender"
    GLSL "330"
    HLSL 50
    MSL 12
    FILES
        shaders/resolve.frag
)
# The colour pass with Texture Slot layers and shadow-map lookups (R4H§4.3,
# §10), used only by such items / frames.
qt_add_shaders(obcrender "obcrender_scene_ext"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_EXTENDED
    FILES
        shaders/scene.frag
    OUTPUTS
        shaders/scene_ext.frag.qsb
)
# The classic texture-unit chain (render/multitexture.md MTX§4, §5): the colour pass of a V3
# drawing with several texture units or INTERPOLATE with a factor; its vertex stage also serves
# the shader-plugin stages (their template reads the further units). One unit: the plain pass.
qt_add_shaders(obcrender "obcrender_scene_mt_vert"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_MULTITEXTURE
    FILES shaders/scene.vert
    OUTPUTS shaders/scene_mt.vert.qsb
)
qt_add_shaders(obcrender "obcrender_scene_mt"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_MULTITEXTURE
    FILES shaders/scene.frag
    OUTPUTS shaders/scene_mt.frag.qsb
)
# Particle sets of plugins (SDK ABI 1.22, SKA§34.1): instanced quads, the plain vertex stage and the one
# of the texture-unit chain and the shader-plugin stages; the fragment stages are the usual ones.
qt_add_shaders(obcrender "obcrender_scene_particle_vert"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_PARTICLE
    FILES shaders/scene.vert
    OUTPUTS shaders/scene_particle.vert.qsb
)
qt_add_shaders(obcrender "obcrender_scene_particle_mt_vert"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_PARTICLE OBC_MULTITEXTURE
    FILES shaders/scene.vert
    OUTPUTS shaders/scene_particle_mt.vert.qsb
)
# Sharp text (render/text-v4.md TV§7.1): the colour pass with one quad per glyph whose
# coverage comes from the outline curves (SharpText.h); plain and extended.
qt_add_shaders(obcrender "obcrender_scene_sharp_vert"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_SHARP
    FILES shaders/scene.vert
    OUTPUTS shaders/scene_sharp.vert.qsb
)
qt_add_shaders(obcrender "obcrender_scene_sharp"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_SHARP
    FILES shaders/scene.frag
    OUTPUTS shaders/scene_sharp.frag.qsb
)
qt_add_shaders(obcrender "obcrender_scene_sharp_ext"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES "OBC_SHARP;OBC_EXTENDED"
    FILES shaders/scene.frag
    OUTPUTS shaders/scene_sharp_ext.frag.qsb
)
# The pre-pass with the material target of SSR (R4P§2).
qt_add_shaders(obcrender "obcrender_prepass_ssr"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_SSR
    FILES shaders/prepass.frag
    OUTPUTS shaders/prepass_ssr.frag.qsb
)
# The pre-pass's second layer for SSAO: the nearest semi-transparent surface in
# front of the opaque one, with its alpha (R4P§1.1).
qt_add_shaders(obcrender "obcrender_prepass_ao"
    PREFIX "/obcrender"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    DEFINES OBC_AO_LAYER
    FILES shaders/prepass.frag
    OUTPUTS shaders/prepass_ao.frag.qsb
)
# Skinning on the graphics card (gpu-skinning.md): a compute shader; where the backend has
# none the renderer deforms on the CPU.
qt_add_shaders(obcrender "obcrender_skin_shaders"
    PREFIX "/obcrender"
    GLSL "310es,430"
    HLSL 50
    MSL 12
    FILES
        shaders/skin.comp
)
# Ray-traced reflections (v4/rt-reflections.md, an OBC extension): a compute shader with
# ray queries, SPIR-V only; the renderer hands it to Vulkan itself (RtReflections.cpp).
qt_add_shaders(obcrender "obcrender_rt_shaders"
    PREFIX "/obcrender"
    NOGLSL NOHLSL NOMSL
    FILES
        shaders/rtreflect.comp
)
# The plugin host's side: no contraction of floating-point expressions (SKM§3.1).
set_source_files_properties(HostServices.cpp LiveScene.cpp Plugin.cpp PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:GNU,Clang>:-ffp-contract=off>")
# The fragment shader's source is the stage template v1 of shader plugins: the
# host composes stages into it when a module ships no precompiled pack (SKA§10.2).
# The built-in default environment of V4 image-based lighting (v4/ibl.md R4E§2).
if(OBC_ENGINE_DATA)
    qt_add_resources(obcrender "obcrender_environment" PREFIX "/obcrender" FILES data/default_env.pfm)
    target_compile_definitions(obcrender PRIVATE OBC_ENGINE_DATA=1)
endif()
# The LTC table of area lights (v4/lights.md R4L§5.1), fitted by `obcrender ltc-fit`.
qt_add_resources(obcrender "obcrender_ltc" PREFIX "/obcrender" FILES data/ltc_ggx.bin)
qt_add_resources(obcrender "obcrender_stage_template" PREFIX "/obcrender/template" FILES shaders/scene.frag)
target_compile_options(obcrender PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
