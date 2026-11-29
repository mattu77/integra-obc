# The Cylinder3 plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Cylinder3
    ID          org.integra.obc.cylinder3
    VERSION     1.0.0
    DESCRIPTION "Cylinder 3 geometry (open, bevelled, with a hole)"
    CLASSES     GEOMETRY:Cylinder3
    SOURCES     Cylinder3.cpp Cylinder3Params.h
    ICONS       icons/Cylinder3.svg
    LINK        obc_geomkit obc_cylinder
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
