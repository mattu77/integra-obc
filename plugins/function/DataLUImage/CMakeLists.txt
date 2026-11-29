# The DataLUImage plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataLUImage
    ID          org.integra.obc.dataluimage
    VERSION     1.0.0
    DESCRIPTION "DataLUImage (a data field looks up a texture image)"
    CLASSES     CONTAINER_FUNCTION:DataLUImage
    SOURCES     DataLUImage.cpp DataLUImageParams.h
    ICONS       icons/DataLUImage.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
