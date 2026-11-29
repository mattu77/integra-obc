# The ControlImage plugin module (PCT).
obc_add_plugin(ControlImage
    ID          org.integra.obc.controlimage
    VERSION     1.0.0
    DESCRIPTION "ControlImage (a template field for the texture image)"
    CLASSES     CONTAINER_FUNCTION:ControlImage
    SOURCES     ControlImage.cpp ControlImageParams.h
    ICONS       icons/ControlImage.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
