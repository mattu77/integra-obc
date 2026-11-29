# The DataKeyTime plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataKeyTime
    ID          org.integra.obc.datakeytime
    VERSION     1.0.0
    DESCRIPTION "DataKeyTime (a data field moves a keyframe)"
    CLASSES     CONTAINER_FUNCTION:DataKeyTime
    SOURCES     DataKeyTime.cpp DataKeyTimeParams.h
    ICONS       icons/DataKeyTime.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
