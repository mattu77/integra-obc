# The TFxColorPerVertex plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(TFxColorPerVertex
    ID          org.integra.obc.tfxcolorpervertex
    VERSION     1.0.0
    DESCRIPTION "TFX Vertex Color (a colour gradient over the text)"
    CLASSES     CONTAINER_FUNCTION:TFxColorPerVertex
    SOURCES     TFxColorPerVertex.cpp TFxColorPerVertexParams.h
    ICONS       icons/TFxColorPerVertex.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
