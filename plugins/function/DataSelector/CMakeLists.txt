# The DataSelector plugin module (PDP).
obc_add_plugin(DataSelector
    ID          org.integra.obc.dataselector
    VERSION     1.0.0
    DESCRIPTION "DataSelector (a data field selects one child)"
    CLASSES     CONTAINER_FUNCTION:DataSelector
    SOURCES     DataSelector.cpp DataSelectorParams.h
    ICONS       icons/DataSelector.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
