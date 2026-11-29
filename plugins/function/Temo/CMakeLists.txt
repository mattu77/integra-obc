# The Temo plugin module (PB2E / PB2T).
obc_add_plugin(Temo
    ID          org.integra.obc.temo
    VERSION     1.0.0
    DESCRIPTION "Temo tile animation (one tile of a tiled texture)"
    CLASSES     CONTAINER_FUNCTION:Temo
    SOURCES     Temo.cpp TemoParams.h
    ICONS       icons/Temo.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
