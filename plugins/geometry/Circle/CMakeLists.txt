# The Circle plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Circle
    ID          org.integra.obc.circle
    VERSION     1.0.0
    DESCRIPTION "Circle geometry"
    CLASSES     GEOMETRY:Circle
    SOURCES     Circle.cpp CircleParams.h
    ICONS       icons/Circle.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
