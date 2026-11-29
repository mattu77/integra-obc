# The VertexSkin plugin module (specs/plugins/vertex-skin.md).
obc_add_plugin(VertexSkin
    ID          org.integra.obc.vertexskin
    VERSION     1.0.0
    DESCRIPTION "Vertex Skin function (deforms a mesh by its bones)"
    CLASSES     CONTAINER_FUNCTION:VertexSkin
    SOURCES     VertexSkin.cpp VertexSkinParams.h
    ICONS       icons/VertexSkin.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
