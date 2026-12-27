# The Modern Particle System module (specs/plugins/particles.md PRT§1.6, §4.2, §5.3): a renderer shader
# (V4 material) on the simulation core plugins/common/particles, drawn through PRTC (SKA§34).
obc_add_plugin(ParticleSystem
    ID          org.integra.obc.particlesystem
    VERSION     1.0.0
    DESCRIPTION "Particle System (Modern renderer shader)"
    CLASSES     RENDERER_SHADER:ParticleSystem
    SOURCES     ParticleSystem.cpp ParticleSystemParams.h
    ICONS       icons/ParticleSystem.svg
    LINK        obc_particles
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "ASST 1" "PRTC 1")
