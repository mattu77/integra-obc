# The 2DLine plugin module (PB4B§15).
obc_add_plugin(2DLine
    ID          org.integra.obc.2dline
    VERSION     1.0.0
    DESCRIPTION "2D Line geometry (mitred band along typed points)"
    CLASSES     GEOMETRY:2DLine
    SOURCES     2DLine.cpp 2DLineParams.h
    ICONS       icons/2DLine.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
