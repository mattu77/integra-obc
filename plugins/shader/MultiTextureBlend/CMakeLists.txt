# The MultiTextureBlend plugin module (PB4G§2.12).
obc_add_plugin(MultiTextureBlend
    ID          org.integra.obc.multitextureblend
    VERSION     1.0.0
    DESCRIPTION "Multi-texture blend shader (two texture units mixed)"
    CLASSES     SHADER:MultiTextureBlend
    SOURCES     MultiTextureBlend.cpp MultiTextureBlendParams.h
    ICONS       icons/MultiTextureBlend.svg
    STAGES      stages/MultiTextureBlend.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
