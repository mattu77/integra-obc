# The BackGroundClip plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(BackGroundClip
    ID          org.integra.obc.backgroundclip
    VERSION     1.0.0
    DESCRIPTION "Background clip (scene plugin; no sequence loader in OBC)"
    CLASSES     SCENE_FUNCTION:BackGroundClip
    SOURCES     BackGroundClip.cpp BackGroundClipParams.h
    ICONS       icons/BackGroundClip.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
