# The BoundingActions plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(BoundingActions
    ID          org.integra.obc.boundingactions
    VERSION     1.0.0
    DESCRIPTION "Bounding Action function (commands with the box size)"
    CLASSES     CONTAINER_FUNCTION:BoundingActions
    SOURCES     BoundingActions.cpp BoundingActionsParams.h
    ICONS       icons/BoundingActions.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
