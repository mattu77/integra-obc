# The Wall plugin module (PB4B§7).
obc_add_plugin(Wall
    ID          org.integra.obc.wall
    VERSION     1.0.0
    DESCRIPTION "Wall geometry (vertical strip along an elliptic arc)"
    CLASSES     GEOMETRY:Wall
    SOURCES     Wall.cpp WallParams.h
    ICONS       icons/Wall.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
