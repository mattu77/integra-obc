# The FilterBlur plugin module (PB4G§2.1).
obc_add_plugin(FilterBlur
    ID          org.integra.obc.filterblur
    VERSION     1.0.0
    DESCRIPTION "Blur shader (a texture blur)"
    CLASSES     SHADER:FilterBlur
    SOURCES     FilterBlur.cpp FilterBlurParams.h
    ICONS       icons/FilterBlur.svg
    STAGES      stages/FilterBlur.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
