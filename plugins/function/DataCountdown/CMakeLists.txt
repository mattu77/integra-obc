# The DataCountdown plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataCountdown
    ID          org.integra.obc.datacountdown
    VERSION     1.0.0
    DESCRIPTION "DataCountdown (time left to a target as data fields)"
    CLASSES     CONTAINER_FUNCTION:DataCountdown
    SOURCES     DataCountdown.cpp DataCountdownParams.h
    ICONS       icons/DataCountdown.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 2" "ANIM 2")
