# The Noggi plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Noggi
    ID          org.integra.obc.noggi
    VERSION     1.0.0
    DESCRIPTION "Noggi geometry (rounded, bevelled, sheared rectangle)"
    CLASSES     GEOMETRY:Noggi
    SOURCES     Noggi.cpp NoggiParams.h
    ICONS       icons/Noggi.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
