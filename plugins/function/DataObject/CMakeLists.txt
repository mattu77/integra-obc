# The DataObject plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataObject
    ID          org.integra.obc.dataobject
    VERSION     1.0.0
    DESCRIPTION "DataObject (a data field of a .dp object type)"
    CLASSES     CONTAINER_FUNCTION:DataObject
    SOURCES     DataObject.cpp DataObjectParams.h
    ICONS       icons/DataObject.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
