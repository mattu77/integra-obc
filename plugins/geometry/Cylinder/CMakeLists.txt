# The Cylinder plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Cylinder
    ID          org.integra.obc.cylinder
    VERSION     1.0.0
    DESCRIPTION "Cylinder geometry (open, with a hole)"
    CLASSES     GEOMETRY:Cylinder
    SOURCES     Cylinder.cpp CylinderParams.h
    ICONS       icons/Cylinder.svg
    LINK        obc_geomkit obc_cylinder
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
