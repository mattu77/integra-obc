# Composes a stage function into the stage template (SKA§10.2, SKB§4.4):
#   cmake -DTEMPLATE=<scene.frag> -DSTAGE=<Name.glsl> -DOUT=<composed.frag> -P OBCComposeStage.cmake
# The host composes the same text at run time (pluginhost/StageComposer).
file(READ "${TEMPLATE}" templ)
file(READ "${STAGE}" stage)
string(REPLACE "#version 440\n" "#version 440\n#define OBC_STAGE 1\n" templ "${templ}")
string(REPLACE "// @OBC_STAGE_FUNCTION@\n" "${stage}" templ "${templ}")
file(WRITE "${OUT}" "${templ}")
