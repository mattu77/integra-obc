# The DataObjectTracker plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataObjectTracker
    ID          org.integra.obc.dataobjecttracker
    VERSION     1.0.0
    DESCRIPTION "DataObjectTracker (a container property into a .dp object field)"
    CLASSES     CONTAINER_FUNCTION:DataObjectTracker
    SOURCES     DataObjectTracker.cpp DataObjectTrackerParams.h
    ICONS       icons/DataObjectTracker.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
