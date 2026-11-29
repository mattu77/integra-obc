# The FilterRadialBlur plugin module (PB4G§2.2).
obc_add_plugin(FilterRadialBlur
    ID          org.integra.obc.filterradialblur
    VERSION     1.0.0
    DESCRIPTION "Radial blur shader (a texture blur toward a centre)"
    CLASSES     SHADER:FilterRadialBlur
    SOURCES     FilterRadialBlur.cpp FilterRadialBlurParams.h
    ICONS       icons/FilterRadialBlur.svg
    STAGES      stages/FilterRadialBlur.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
