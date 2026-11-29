# The AlignTextByCharacter plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(AlignTextByCharacter
    ID          org.integra.obc.aligntextbycharacter
    VERSION     1.0.0
    DESCRIPTION "Align Character (V4 text lines aligned on a token)"
    CLASSES     CONTAINER_FUNCTION:AlignTextByCharacter
    SOURCES     AlignTextByCharacter.cpp AlignTextByCharacterParams.h
    ICONS       icons/AlignTextByCharacter.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
