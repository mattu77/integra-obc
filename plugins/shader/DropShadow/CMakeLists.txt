# The DropShadow plugin module (PB4G§2.4).
obc_add_plugin(DropShadow
    ID          org.integra.obc.dropshadow
    VERSION     1.0.0
    DESCRIPTION "Drop shadow shader (a 2D shadow of the texture alpha)"
    CLASSES     SHADER:DropShadow
    SOURCES     DropShadow.cpp DropShadowParams.h
    ICONS       icons/DropShadow.svg
    STAGES      stages/DropShadow.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
