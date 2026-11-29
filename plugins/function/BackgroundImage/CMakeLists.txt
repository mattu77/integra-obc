# The BackgroundImage plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(BackgroundImage
    ID          org.integra.obc.backgroundimage
    VERSION     1.0.0
    DESCRIPTION "Background (scene plugin: an image behind the scene)"
    CLASSES     SCENE_FUNCTION:BackgroundImage
    SOURCES     BackgroundImage.cpp BackgroundImageParams.h
    ICONS       icons/BackgroundImage.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
