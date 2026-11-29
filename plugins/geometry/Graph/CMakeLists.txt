# The Graph (PB4M§9) plugin module (specs/plugins/b4m.md).
obc_add_plugin(Graph
    ID          org.integra.obc.graph
    VERSION     1.0.0
    DESCRIPTION "Graph geometry (a polyline of up to 50 points)"
    CLASSES     GEOMETRY:Graph
    SOURCES     Graph.cpp GraphParams.h
    ICONS       icons/Graph.svg
    LINK        obc_charts
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
