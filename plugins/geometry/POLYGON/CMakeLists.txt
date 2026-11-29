# The POLYGON plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(POLYGON
    ID          org.integra.obc.polygon
    VERSION     1.0.0
    DESCRIPTION "POLYGON geometry (draws nothing for a fresh instance)"
    CLASSES     GEOMETRY:POLYGON
    SOURCES     POLYGON.cpp POLYGONParams.h
    ICONS       icons/POLYGON.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
