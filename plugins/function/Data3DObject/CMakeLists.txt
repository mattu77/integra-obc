# The Data3DObject plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(Data3DObject
    ID          org.integra.obc.data3dobject
    VERSION     1.0.0
    DESCRIPTION "Data3DObject (a data field selects an object to load)"
    CLASSES     CONTAINER_FUNCTION:Data3DObject
    SOURCES     Data3DObject.cpp Data3DObjectParams.h
    ICONS       icons/Data3DObject.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
