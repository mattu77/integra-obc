# The TFxVertexExplode plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(TFxVertexExplode
    ID          org.integra.obc.tfxvertexexplode
    VERSION     1.0.0
    DESCRIPTION "TFX Vertex Explode (glyph pieces flying apart)"
    CLASSES     CONTAINER_FUNCTION:TFxVertexExplode
    SOURCES     TFxVertexExplode.cpp TFxVertexExplodeParams.h
    ICONS       icons/TFxVertexExplode.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
