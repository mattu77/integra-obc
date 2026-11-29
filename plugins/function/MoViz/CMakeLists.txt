# The MoViz plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(MoViz
    ID          org.integra.obc.moviz
    VERSION     1.0.0
    DESCRIPTION "MoViz (clip player texture; no clip backend in OBC)"
    CLASSES     CONTAINER_FUNCTION:MoViz
    SOURCES     MoViz.cpp MoVizParams.h
    ICONS       icons/MoViz.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
