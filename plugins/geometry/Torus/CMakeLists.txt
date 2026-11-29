# The Torus plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Torus
    ID          org.integra.obc.torus
    VERSION     1.0.0
    DESCRIPTION "Torus geometry"
    CLASSES     GEOMETRY:Torus
    SOURCES     Torus.cpp TorusParams.h
    ICONS       icons/Torus.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
