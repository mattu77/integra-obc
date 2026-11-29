# The FrameMask plugin module (PB4G§2.6).
obc_add_plugin(FrameMask
    ID          org.integra.obc.framemask
    VERSION     1.0.0
    DESCRIPTION "Frame mask shader (soft screen-space frame edges)"
    CLASSES     SHADER:FrameMask
    SOURCES     FrameMask.cpp FrameMaskParams.h
    ICONS       icons/FrameMask.svg
    STAGES      stages/FrameMask.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
