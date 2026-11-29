# The DataSwitch plugin module (PDP).
obc_add_plugin(DataSwitch
    ID          org.integra.obc.dataswitch
    VERSION     1.0.0
    DESCRIPTION "DataSwitch (a data field into the active flag)"
    CLASSES     CONTAINER_FUNCTION:DataSwitch
    SOURCES     DataSwitch.cpp DataSwitchParams.h
    ICONS       icons/DataSwitch.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
