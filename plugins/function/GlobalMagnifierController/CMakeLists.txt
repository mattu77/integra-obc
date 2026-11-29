# The GlobalMagnifierController plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(GlobalMagnifierController
    ID          org.integra.obc.globalmagnifiercontroller
    VERSION     1.0.0
    DESCRIPTION "Global Magnifier Controller (drives the global magnifier)"
    CLASSES     CONTAINER_FUNCTION:GlobalMagnifierController
    SOURCES     GlobalMagnifierController.cpp GlobalMagnifierControllerParams.h
    ICONS       icons/GlobalMagnifierController.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
