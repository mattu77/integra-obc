# The TexComponent plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(TexComponent
    ID          org.integra.obc.texcomponent
    VERSION     1.0.0
    DESCRIPTION "TexComp (texel component filter of the classic texture)"
    CLASSES     CONTAINER_FUNCTION:TexComponent
    SOURCES     TexComponent.cpp TexComponentParams.h
    ICONS       icons/TexComponent.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
