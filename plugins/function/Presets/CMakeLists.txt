# The Presets plugin module (PC3).
obc_add_plugin(Presets
    ID          org.integra.obc.presets
    VERSION     1.0.0
    DESCRIPTION "Presets scene plugin (named preset directors)"
    CLASSES     SCENE_FUNCTION:Presets
    SOURCES     Presets.cpp PresetsParams.h
    ICONS       icons/Presets.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
