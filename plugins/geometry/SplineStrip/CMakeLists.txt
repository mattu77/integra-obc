# The SplineStrip plugin module (PB4B§12).
obc_add_plugin(SplineStrip
    ID          org.integra.obc.splinestrip
    VERSION     1.0.0
    DESCRIPTION "Spline Strip geometry (shape swept along stored nodes, node markers)"
    CLASSES     GEOMETRY:SplineStrip
    SOURCES     SplineStrip.cpp SplineStripParams.h
    ICONS       icons/SplineStrip.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
