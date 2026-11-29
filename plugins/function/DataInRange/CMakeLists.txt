# The DataInRange plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataInRange
    ID          org.integra.obc.datainrange
    VERSION     1.0.0
    DESCRIPTION "DataInRange (the text of the range a data field falls in)"
    CLASSES     CONTAINER_FUNCTION:DataInRange
    SOURCES     DataInRange.cpp DataInRangeParams.h
    ICONS       icons/DataInRange.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
