# The Cartoon plugin module (PB4G§2.8).
obc_add_plugin(Cartoon
    ID          org.integra.obc.cartoon
    VERSION     1.0.0
    DESCRIPTION "Cartoon shader (banded toon shading with a silhouette)"
    CLASSES     SHADER:Cartoon
    SOURCES     Cartoon.cpp CartoonParams.h
    ICONS       icons/Cartoon.svg
    STAGES      stages/Cartoon.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
