# The DataParamTracker plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataParamTracker
    ID          org.integra.obc.dataparamtracker
    VERSION     1.0.0
    DESCRIPTION "DataParamTracker (a parameter's value into a data field at render)"
    CLASSES     CONTAINER_FUNCTION:DataParamTracker
    SOURCES     DataParamTracker.cpp DataParamTrackerParams.h
    ICONS       icons/DataParamTracker.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
