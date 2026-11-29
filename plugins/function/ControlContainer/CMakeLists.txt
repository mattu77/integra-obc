# The ControlContainer plugin module (PC2).
obc_add_plugin(ControlContainer
    ID          org.integra.obc.controlcontainer
    VERSION     1.0.0
    DESCRIPTION "ControlContainer (template fields for a container)"
    CLASSES     CONTAINER_FUNCTION:ControlContainer
    SOURCES     ControlContainer.cpp ControlContainerParams.h
    ICONS       icons/ControlContainer.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
