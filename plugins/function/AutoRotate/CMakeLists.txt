# The AutoRotate plugin module (specs/plugins/b4c.md PB4C§11).
obc_add_plugin(AutoRotate
    ID          org.integra.obc.autorotate
    VERSION     1.0.0
    DESCRIPTION "Auto Rotate (rotates its container continuously)"
    CLASSES     CONTAINER_FUNCTION:AutoRotate
    SOURCES     AutoRotate.cpp AutoRotateParams.h
    ICONS       icons/AutoRotate.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
