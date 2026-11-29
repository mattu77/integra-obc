# The Grid plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Grid
    ID          org.integra.obc.grid
    VERSION     1.0.0
    DESCRIPTION "Grid Arrange function (children in rows and columns)"
    CLASSES     CONTAINER_FUNCTION:Grid
    SOURCES     Grid.cpp GridParams.h
    ICONS       icons/Grid.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
