# The LightingShader plugin module (PB4G§2.10).
obc_add_plugin(LightingShader
    ID          org.integra.obc.lightingshader
    VERSION     1.0.0
    DESCRIPTION "Per-pixel lighting shader (the classic lighting per fragment)"
    CLASSES     SHADER:LightingShader
    SOURCES     LightingShader.cpp LightingShaderParams.h
    ICONS       icons/LightingShader.svg
    STAGES      stages/LightingShader.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
