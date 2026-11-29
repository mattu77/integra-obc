# The VertexBone plugin module (specs/plugins/vertex-skin.md).
obc_add_plugin(VertexBone
    ID          org.integra.obc.vertexbone
    VERSION     1.0.0
    DESCRIPTION "Vertex Bone function (a bone of a skinned mesh)"
    CLASSES     CONTAINER_FUNCTION:VertexBone
    SOURCES     VertexBone.cpp VertexBoneParams.h
    ICONS       icons/VertexBone.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
