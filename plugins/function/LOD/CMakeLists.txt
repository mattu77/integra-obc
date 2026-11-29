# The LOD plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(LOD
    ID          org.integra.obc.lod
    VERSION     1.0.0
    DESCRIPTION "Level of Detail (shows one child by the camera distance)"
    CLASSES     CONTAINER_FUNCTION:LOD
    SOURCES     LOD.cpp LODParams.h
    ICONS       icons/LOD.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4")
