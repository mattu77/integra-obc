# The Arrow plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Arrow
    ID          org.integra.obc.arrow
    VERSION     1.0.0
    DESCRIPTION "Arrow geometry"
    CLASSES     GEOMETRY:Arrow
    SOURCES     Arrow.cpp ArrowParams.h
    ICONS       icons/Arrow.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
