# The ControlSignContainer plugin module (PC3).
obc_add_plugin(ControlSignContainer
    ID          org.integra.obc.controlsigncontainer
    VERSION     1.0.0
    DESCRIPTION "ControlSignContainer (shows one child by the sign of the input)"
    CLASSES     CONTAINER_FUNCTION:ControlSignContainer
    SOURCES     ControlSignContainer.cpp ControlSignContainerParams.h
    ICONS       icons/ControlSignContainer.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
