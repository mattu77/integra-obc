# The LODManager plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(LODManager
    ID          org.integra.obc.lodmanager
    VERSION     1.0.0
    DESCRIPTION "Level of Detail Manager (scene reference zoom and scale for LOD)"
    CLASSES     SCENE_FUNCTION:LODManager
    SOURCES     LODManager.cpp LODManagerParams.h
    ICONS       icons/LODManager.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
