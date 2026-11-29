# The FilterSepia plugin module (PB2E).
obc_add_plugin(FilterSepia
    ID          org.integra.obc.filtersepia
    VERSION     1.0.0
    DESCRIPTION "Sepia shader (a duotone colour stage)"
    CLASSES     SHADER:FilterSepia
    SOURCES     FilterSepia.cpp FilterSepiaParams.h
    ICONS       icons/FilterSepia.svg
    STAGES      stages/FilterSepia.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
