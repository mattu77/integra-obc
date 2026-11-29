# The Wave plugin module (PB4B§8).
obc_add_plugin(Wave
    ID          org.integra.obc.wave
    VERSION     1.0.0
    DESCRIPTION "Wave geometry (grid with a wave or envelope height field)"
    CLASSES     GEOMETRY:Wave
    SOURCES     Wave.cpp WaveParams.h
    ICONS       icons/Wave.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
