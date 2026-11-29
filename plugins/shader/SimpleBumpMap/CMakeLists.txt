# The SimpleBumpMap plugin module (PB4G§2.7).
obc_add_plugin(SimpleBumpMap
    ID          org.integra.obc.simplebumpmap
    VERSION     1.0.0
    DESCRIPTION "Simple bump map shader (per-pixel lighting with a normal map)"
    CLASSES     SHADER:SimpleBumpMap
    SOURCES     SimpleBumpMap.cpp SimpleBumpMapParams.h
    ICONS       icons/SimpleBumpMap.svg
    STAGES      stages/SimpleBumpMap.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
