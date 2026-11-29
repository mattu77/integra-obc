# The SoftMask plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(SoftMask
    ID          org.integra.obc.softmask
    VERSION     1.0.0
    DESCRIPTION "SoftMask shader (a soft edge alpha stage)"
    CLASSES     SHADER:SoftMask
    SOURCES     SoftMask.cpp SoftMaskParams.h
    ICONS       icons/SoftMask.svg
    STAGES      stages/SoftMask.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
