# The CircleArrange plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(CircleArrange
    ID          org.integra.obc.circlearrange
    VERSION     1.0.0
    DESCRIPTION "Circle Arrange function (children on rings)"
    CLASSES     CONTAINER_FUNCTION:CircleArrange
    SOURCES     CircleArrange.cpp CircleArrangeParams.h
    ICONS       icons/CircleArrange.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
