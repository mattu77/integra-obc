# The DataArrow plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataArrow
    ID          org.integra.obc.dataarrow
    VERSION     1.0.0
    DESCRIPTION "DataArrow (data field to the points of an Arrow)"
    CLASSES     CONTAINER_FUNCTION:DataArrow
    SOURCES     DataArrow.cpp DataArrowParams.h
    ICONS       icons/DataArrow.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
