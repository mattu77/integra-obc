# The DataTemo plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataTemo
    ID          org.integra.obc.datatemo
    VERSION     1.0.0
    DESCRIPTION "DataTemo (a data field selects a texture tile)"
    CLASSES     CONTAINER_FUNCTION:DataTemo
    SOURCES     DataTemo.cpp DataTemoParams.h
    ICONS       icons/DataTemo.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
