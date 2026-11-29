# The DataKey plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataKey
    ID          org.integra.obc.datakey
    VERSION     1.0.0
    DESCRIPTION "DataKey (keyboard input into a data field)"
    CLASSES     CONTAINER_FUNCTION:DataKey
    SOURCES     DataKey.cpp DataKeyParams.h
    ICONS       icons/DataKey.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
