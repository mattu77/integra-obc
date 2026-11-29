# The Coco plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(Coco
    ID          org.integra.obc.coco
    VERSION     1.0.0
    DESCRIPTION "Coco (copies the container)"
    CLASSES     CONTAINER_FUNCTION:Coco
    SOURCES     Coco.cpp CocoParams.h
    ICONS       icons/Coco.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4")
