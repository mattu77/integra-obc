# The TrioScroll plugin module (PB2T / PB2E / PB2G).
obc_add_plugin(TrioScroll
    ID          org.integra.obc.trioscroll
    VERSION     1.0.0
    DESCRIPTION "TrioScroll credits geometry (bounds outline, element layout)"
    CLASSES     GEOMETRY:TrioScroll
    SOURCES     TrioScroll.cpp TrioScrollParams.h
    ICONS       icons/TrioScroll.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "GEOM 1")
