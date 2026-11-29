# The Object_Zoom plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(Object_Zoom
    ID          org.integra.obc.object_zoom
    VERSION     1.0.0
    DESCRIPTION "Object Zoom (zooms a container towards the camera)"
    CLASSES     CONTAINER_FUNCTION:Object_Zoom
    SOURCES     Object_Zoom.cpp Object_ZoomParams.h
    ICONS       icons/Object_Zoom.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4")
