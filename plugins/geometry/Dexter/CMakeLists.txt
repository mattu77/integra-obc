# The Dexter (PB4M§2) plugin module (specs/plugins/b4m.md).
obc_add_plugin(Dexter
    ID          org.integra.obc.dexter
    VERSION     1.0.0
    DESCRIPTION "Dexter ticker geometry (built text items and loop copies)"
    CLASSES     GEOMETRY:Dexter
    SOURCES     Dexter.cpp DexterParams.h
    ICONS       icons/Dexter.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "GEOM 1")
