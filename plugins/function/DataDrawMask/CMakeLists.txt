# The DataDrawMask plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataDrawMask
    ID          org.integra.obc.datadrawmask
    VERSION     1.0.0
    DESCRIPTION "DataDrawMask (a data field to the draw mask)"
    CLASSES     CONTAINER_FUNCTION:DataDrawMask
    SOURCES     DataDrawMask.cpp DataDrawMaskParams.h
    ICONS       icons/DataDrawMask.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
