# The Sphere plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Sphere
    ID          org.integra.obc.sphere
    VERSION     1.0.0
    DESCRIPTION "Sphere geometry"
    CLASSES     GEOMETRY:Sphere
    SOURCES     Sphere.cpp SphereParams.h
    ICONS       icons/Sphere.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
