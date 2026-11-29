# The ControlGeom plugin module (PCT).
obc_add_plugin(ControlGeom
    ID          org.integra.obc.controlgeom
    VERSION     1.0.0
    DESCRIPTION "ControlGeom (a template field that loads an object)"
    CLASSES     CONTAINER_FUNCTION:ControlGeom
    SOURCES     ControlGeom.cpp ControlGeomParams.h
    ICONS       icons/ControlGeom.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
