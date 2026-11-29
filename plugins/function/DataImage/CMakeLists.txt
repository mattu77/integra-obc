# The DataImage plugin module (PDP).
obc_add_plugin(DataImage
    ID          org.integra.obc.dataimage
    VERSION     1.0.0
    DESCRIPTION "DataImage (a data field into the texture image)"
    CLASSES     CONTAINER_FUNCTION:DataImage
    SOURCES     DataImage.cpp DataImageParams.h
    ICONS       icons/DataImage.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1" "DATA 1")
