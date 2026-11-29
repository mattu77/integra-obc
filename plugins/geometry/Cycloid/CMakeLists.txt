# The Cycloid plugin module (PB4B§4).
obc_add_plugin(Cycloid
    ID          org.integra.obc.cycloid
    VERSION     1.0.0
    DESCRIPTION "Cycloid geometry (epi- / hypocycloid outline, optional hole)"
    CLASSES     GEOMETRY:Cycloid
    SOURCES     Cycloid.cpp CycloidParams.h
    ICONS       icons/Cycloid.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
