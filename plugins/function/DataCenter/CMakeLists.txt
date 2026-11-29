# The DataCenter plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataCenter
    ID          org.integra.obc.datacenter
    VERSION     1.0.0
    DESCRIPTION "DataCenter (a data field into the center)"
    CLASSES     CONTAINER_FUNCTION:DataCenter
    SOURCES     DataCenter.cpp DataCenterParams.h
    ICONS       icons/DataCenter.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
