# The Cone plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Cone
    ID          org.integra.obc.cone
    VERSION     1.0.0
    DESCRIPTION "Cone geometry"
    CLASSES     GEOMETRY:Cone
    SOURCES     Cone.cpp ConeParams.h
    ICONS       icons/Cone.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
