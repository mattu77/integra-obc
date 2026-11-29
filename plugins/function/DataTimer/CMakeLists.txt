# The DataTimer plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataTimer
    ID          org.integra.obc.datatimer
    VERSION     1.0.0
    DESCRIPTION "DataTimer (a periodic DataPool action)"
    CLASSES     CONTAINER_FUNCTION:DataTimer
    SOURCES     DataTimer.cpp DataTimerParams.h
    ICONS       icons/DataTimer.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 2" "ANIM 2")
