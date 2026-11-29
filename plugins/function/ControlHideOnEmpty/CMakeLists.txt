# The ControlHideOnEmpty plugin module (PC3).
obc_add_plugin(ControlHideOnEmpty
    ID          org.integra.obc.controlhideonempty
    VERSION     1.0.0
    DESCRIPTION "ControlHideOnEmpty (hides its container on an empty input)"
    CLASSES     CONTAINER_FUNCTION:ControlHideOnEmpty
    SOURCES     ControlHideOnEmpty.cpp ControlHideOnEmptyParams.h
    ICONS       icons/ControlHideOnEmpty.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
