# The Cyc plugin module (PB4B§5).
obc_add_plugin(Cyc
    ID          org.integra.obc.cyc
    VERSION     1.0.0
    DESCRIPTION "Cyclotron geometry (virtual-studio cyclorama: back wall, corners, test pattern)"
    CLASSES     GEOMETRY:Cyc
    SOURCES     Cyc.cpp CycParams.h
    ICONS       icons/Cyc.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
