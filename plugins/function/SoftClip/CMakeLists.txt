# The SoftClip plugin module (PB2T / PB2E / PB2G).
obc_add_plugin(SoftClip
    ID          org.integra.obc.softclip
    VERSION     1.0.0
    DESCRIPTION "SoftClip (a video clip as texture; not played)"
    CLASSES     CONTAINER_FUNCTION:SoftClip
    SOURCES     SoftClip.cpp SoftClipParams.h
    ICONS       icons/SoftClip.svg
    REQUIRES    "CORE 1" "PARM 1")
