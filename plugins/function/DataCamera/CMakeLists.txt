# The DataCamera plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataCamera
    ID          org.integra.obc.datacamera
    VERSION     1.0.0
    DESCRIPTION "DataCamera (a data field into a scene camera)"
    CLASSES     CONTAINER_FUNCTION:DataCamera
    SOURCES     DataCamera.cpp DataCameraParams.h
    ICONS       icons/DataCamera.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
