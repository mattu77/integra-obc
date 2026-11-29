# The FilterSharpen plugin module (PB4G§2.3).
obc_add_plugin(FilterSharpen
    ID          org.integra.obc.filtersharpen
    VERSION     1.0.0
    DESCRIPTION "Sharpen shader (an unsharp mask on the texture)"
    CLASSES     SHADER:FilterSharpen
    SOURCES     FilterSharpen.cpp FilterSharpenParams.h
    ICONS       icons/FilterSharpen.svg
    STAGES      stages/FilterSharpen.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
