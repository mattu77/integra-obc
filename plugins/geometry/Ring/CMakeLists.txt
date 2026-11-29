# The Ring plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Ring
    ID          org.integra.obc.ring
    VERSION     1.0.0
    DESCRIPTION "Ring geometry (an arc band)"
    CLASSES     GEOMETRY:Ring
    SOURCES     Ring.cpp RingParams.h
    ICONS       icons/Ring.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
