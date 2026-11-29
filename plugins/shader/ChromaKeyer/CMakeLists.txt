# The ChromaKeyer plugin module (PB4G§2.13).
obc_add_plugin(ChromaKeyer
    ID          org.integra.obc.chromakeyer
    VERSION     1.0.0
    DESCRIPTION "Chroma keyer shader (a video key as the container alpha)"
    CLASSES     SHADER:ChromaKeyer
    SOURCES     ChromaKeyer.cpp ChromaKeyerParams.h
    ICONS       icons/ChromaKeyer.svg
    STAGES      stages/ChromaKeyer.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
