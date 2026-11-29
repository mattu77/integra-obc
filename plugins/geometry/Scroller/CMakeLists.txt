# The Scroller plugin module (PB2T / PB2E / PB2G).
obc_add_plugin(Scroller
    ID          org.integra.obc.scroller
    VERSION     1.0.0
    DESCRIPTION "Scroller ticker geometry (bounds outline; no ticker feed)"
    CLASSES     GEOMETRY:Scroller
    SOURCES     Scroller.cpp ScrollerParams.h
    ICONS       icons/Scroller.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
