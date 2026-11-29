# The AnisotropicLight plugin module (PB4G§2.11).
obc_add_plugin(AnisotropicLight
    ID          org.integra.obc.anisotropiclight
    VERSION     1.0.0
    DESCRIPTION "Anisotropic lighting shader (a brushed specular band)"
    CLASSES     SHADER:AnisotropicLight
    SOURCES     AnisotropicLight.cpp AnisotropicLightParams.h
    ICONS       icons/AnisotropicLight.svg
    STAGES      stages/AnisotropicLight.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
