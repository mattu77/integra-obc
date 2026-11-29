# The Triangle plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Triangle
    ID          org.integra.obc.triangle
    VERSION     1.0.0
    DESCRIPTION "Triangle geometry"
    CLASSES     GEOMETRY:Triangle
    SOURCES     Triangle.cpp TriangleParams.h
    ICONS       icons/Triangle.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
