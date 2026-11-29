# The Pointer plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Pointer
    ID          org.integra.obc.pointer
    VERSION     1.0.0
    DESCRIPTION "Pointer geometry"
    CLASSES     GEOMETRY:Pointer
    SOURCES     Pointer.cpp PointerParams.h
    ICONS       icons/Pointer.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
