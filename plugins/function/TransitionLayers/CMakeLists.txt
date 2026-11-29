# The TransitionLayers (PB4M§13) plugin module (specs/plugins/b4m.md).
obc_add_plugin(TransitionLayers
    ID          org.integra.obc.transitionlayers
    VERSION     1.0.0
    DESCRIPTION "TransitionLayers (the two layer containers of a Trio transition; inert)"
    CLASSES     CONTAINER_FUNCTION:TransitionLayers
    SOURCES     TransitionLayers.cpp TransitionLayersParams.h
    ICONS       icons/TransitionLayers.svg
    REQUIRES    "CORE 1" "PARM 1")
