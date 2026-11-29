# The DataClock plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataClock
    ID          org.integra.obc.dataclock
    VERSION     1.0.0
    DESCRIPTION "DataClock (the host clock as data fields)"
    CLASSES     SCENE_FUNCTION:DataClock
    SOURCES     DataClock.cpp DataClockParams.h
    ICONS       icons/DataClock.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 2" "ANIM 2")
