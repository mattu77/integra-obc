# The DataMinMax plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataMinMax
    ID          org.integra.obc.dataminmax
    VERSION     1.0.0
    DESCRIPTION "DataMinMax (the minimum and maximum of a data array)"
    CLASSES     CONTAINER_FUNCTION:DataMinMax
    SOURCES     DataMinMax.cpp DataMinMaxParams.h
    ICONS       icons/DataMinMax.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
