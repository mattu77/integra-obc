# The DataPosition plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataPosition
    ID          org.integra.obc.dataposition
    VERSION     1.0.0
    DESCRIPTION "DataPosition (a data field into the position)"
    CLASSES     CONTAINER_FUNCTION:DataPosition
    SOURCES     DataPosition.cpp DataPositionParams.h
    ICONS       icons/DataPosition.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
