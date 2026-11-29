# The imageClip plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(imageClip
    ID          org.integra.obc.imageclip
    VERSION     1.0.0
    DESCRIPTION "Image Clip (image-sequence texture; no sequence loader in OBC)"
    CLASSES     CONTAINER_FUNCTION:imageClip
    SOURCES     imageClip.cpp imageClipParams.h
    ICONS       icons/imageClip.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
