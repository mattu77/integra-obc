# The DataTexture plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataTexture
    ID          org.integra.obc.datatexture
    VERSION     1.0.0
    DESCRIPTION "DataTexture (a data field of texture commands)"
    CLASSES     CONTAINER_FUNCTION:DataTexture
    SOURCES     DataTexture.cpp DataTextureParams.h
    ICONS       icons/DataTexture.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
