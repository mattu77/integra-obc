# The BoundingBox plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(BoundingBox
    ID          org.integra.obc.boundingbox
    VERSION     1.0.0
    DESCRIPTION "Bounding Box (overrides the container bounding box)"
    CLASSES     CONTAINER_FUNCTION:BoundingBox
    SOURCES     BoundingBox.cpp BoundingBoxParams.h
    ICONS       icons/BoundingBox.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4")
