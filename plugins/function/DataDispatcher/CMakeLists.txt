# The DataDispatcher plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataDispatcher
    ID          org.integra.obc.datadispatcher
    VERSION     1.0.0
    DESCRIPTION "DataDispatcher (distributes a data structure to parameters)"
    CLASSES     CONTAINER_FUNCTION:DataDispatcher
    SOURCES     DataDispatcher.cpp DataDispatcherParams.h
    ICONS       icons/DataDispatcher.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
