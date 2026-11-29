# The Cogwheel plugin module (PB2G§2).
obc_add_plugin(Cogwheel
    ID          org.integra.obc.cogwheel
    VERSION     1.0.0
    DESCRIPTION "Cogwheel geometry (gear prism, approximate profile)"
    CLASSES     GEOMETRY:Cogwheel
    SOURCES     Cogwheel.cpp CogwheelParams.h
    ICONS       icons/Cogwheel.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
