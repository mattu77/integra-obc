# The BumpMap plugin module (PB4G§2.7).
obc_add_plugin(BumpMap
    ID          org.integra.obc.bumpmap
    VERSION     1.0.0
    DESCRIPTION "Bump map shader (per-pixel lighting with a normal map)"
    CLASSES     SHADER:BumpMap
    SOURCES     BumpMap.cpp BumpMapParams.h
    ICONS       icons/BumpMap.svg
    STAGES      stages/BumpMap.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
