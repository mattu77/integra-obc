# The TextBG plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(TextBG
    ID          org.integra.obc.textbg
    VERSION     1.0.0
    DESCRIPTION "Text BG function (sizes a background to a text)"
    CLASSES     CONTAINER_FUNCTION:TextBG
    SOURCES     TextBG.cpp TextBGParams.h
    ICONS       icons/TextBG.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
