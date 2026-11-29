# The Emboss plugin module (PB4G§2.5).
obc_add_plugin(Emboss
    ID          org.integra.obc.emboss
    VERSION     1.0.0
    DESCRIPTION "Emboss shader (a relief from the texture)"
    CLASSES     SHADER:Emboss
    SOURCES     Emboss.cpp EmbossParams.h
    ICONS       icons/Emboss.svg
    STAGES      stages/Emboss.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
