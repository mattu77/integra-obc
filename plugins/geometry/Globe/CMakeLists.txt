# The Globe plugin module (PB2T / PB2E / PB2G).
obc_add_plugin(Globe
    ID          org.integra.obc.globe
    VERSION     1.0.0
    DESCRIPTION "Globe geometry (approximate map sphere)"
    CLASSES     GEOMETRY:Globe
    SOURCES     Globe.cpp GlobeParams.h
    ICONS       icons/Globe.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
