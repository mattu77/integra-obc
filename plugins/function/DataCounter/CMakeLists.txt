# The DataCounter plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataCounter
    ID          org.integra.obc.datacounter
    VERSION     1.0.0
    DESCRIPTION "DataCounter (counts the notifications of a data field)"
    CLASSES     CONTAINER_FUNCTION:DataCounter
    SOURCES     DataCounter.cpp DataCounterParams.h
    ICONS       icons/DataCounter.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
