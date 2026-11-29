# The Gooch plugin module (PB4G§2.9).
obc_add_plugin(Gooch
    ID          org.integra.obc.gooch
    VERSION     1.0.0
    DESCRIPTION "Gooch shader (cool-to-warm shading)"
    CLASSES     SHADER:Gooch
    SOURCES     Gooch.cpp GoochParams.h
    ICONS       icons/Gooch.svg
    STAGES      stages/Gooch.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
