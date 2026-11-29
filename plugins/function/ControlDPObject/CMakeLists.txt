# The ControlDPObject plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(ControlDPObject
    ID          org.integra.obc.controldpobject
    VERSION     1.0.0
    DESCRIPTION "ControlDPObject (a template field for a DataPool object, with its DataStructure)"
    CLASSES     CONTAINER_FUNCTION:ControlDPObject
    SOURCES     ControlDPObject.cpp ControlDPObjectParams.h
    ICONS       icons/ControlDPObject.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
