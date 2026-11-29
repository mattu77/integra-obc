# The Roll plugin module (PB4B§9).
obc_add_plugin(Roll
    ID          org.integra.obc.roll
    VERSION     1.0.0
    DESCRIPTION "Roll geometry (a sheet rolled up or wiped along a direction)"
    CLASSES     GEOMETRY:Roll
    SOURCES     Roll.cpp RollParams.h
    ICONS       icons/Roll.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
