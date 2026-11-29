# The Graph2d (PB4M§9) plugin module (specs/plugins/b4m.md).
obc_add_plugin(Graph2d
    ID          org.integra.obc.graph2d
    VERSION     1.0.0
    DESCRIPTION "Graph2d geometry (data-file graph; inert without a data source)"
    CLASSES     GEOMETRY:Graph2d
    SOURCES     Graph2d.cpp Graph2dParams.h
    ICONS       icons/Graph2d.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
