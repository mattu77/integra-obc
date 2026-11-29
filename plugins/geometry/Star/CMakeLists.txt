# The Star plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Star
    ID          org.integra.obc.star
    VERSION     1.0.0
    DESCRIPTION "Star geometry"
    CLASSES     GEOMETRY:Star
    SOURCES     Star.cpp StarParams.h
    ICONS       icons/Star.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
