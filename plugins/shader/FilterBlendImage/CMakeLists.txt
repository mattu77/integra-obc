# The FilterBlendImage plugin module (PB2E).
obc_add_plugin(FilterBlendImage
    ID          org.integra.obc.filterblendimage
    VERSION     1.0.0
    DESCRIPTION "Blend Image shader (an image blended over the drawing)"
    CLASSES     SHADER:FilterBlendImage
    SOURCES     FilterBlendImage.cpp FilterBlendImageParams.h
    ICONS       icons/FilterBlendImage.svg
    STAGES      stages/FilterBlendImage.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
