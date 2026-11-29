# The DataWPosition plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataWPosition
    ID          org.integra.obc.datawposition
    VERSION     1.0.0
    DESCRIPTION "DataWPosition (a data field to a world position)"
    CLASSES     CONTAINER_FUNCTION:DataWPosition
    SOURCES     DataWPosition.cpp DataWPositionParams.h
    ICONS       icons/DataWPosition.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
