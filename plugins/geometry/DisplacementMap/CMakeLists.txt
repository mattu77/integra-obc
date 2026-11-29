# The DisplacementMap plugin module (PB4B§14).
obc_add_plugin(DisplacementMap
    ID          org.integra.obc.displacementmap
    VERSION     1.0.0
    DESCRIPTION "Displace geometry (height field from an image)"
    CLASSES     GEOMETRY:DisplacementMap
    SOURCES     DisplacementMap.cpp DisplacementMapParams.h
    ICONS       icons/DisplacementMap.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1" "ASST 1")
