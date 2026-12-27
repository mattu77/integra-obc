# The RealFX plugin module (specs/plugins/particles.md PRT§1.1): the eleven Legacy particle classes.
set(_rfx_params RFxSmoke RFxTurb RFxVortex RFxMagnet RFxLatLong RFxColliderTgt RfxColliderSrc RFxCollisionManager RFx2DSphere RFxClouds RFxFlame)
set(_rfx_headers "")
set(_rfx_icons "")
foreach(c IN LISTS _rfx_params)
    list(APPEND _rfx_headers params/${c}Params.h)
    list(APPEND _rfx_icons icons/${c}.svg)
endforeach()
obc_add_plugin(RealFX
    ID          org.integra.obc.realfx
    VERSION     1.0.0
    DESCRIPTION "RealFX: RFxSmoke particles, their modifiers and shaders (Legacy)"
    CLASSES     GEOMETRY:RFxSmoke CONTAINER_FUNCTION:RFxTurb CONTAINER_FUNCTION:RFxVortex CONTAINER_FUNCTION:RFxMagnet
                CONTAINER_FUNCTION:RFxLatLong CONTAINER_FUNCTION:RFxColliderTgt CONTAINER_FUNCTION:RfxColliderSrc
                SCENE_FUNCTION:RFxCollisionManager SHADER:RFx2DSphere SHADER:RFxClouds SHADER:RFxFlame
    SOURCES     RealFX.cpp ${_rfx_headers}
    ICONS       ${_rfx_icons}
    STAGES      stages/RFx2DSphere.glsl stages/RFxClouds.glsl stages/RFxFlame.glsl
    REQUIRES    "CORE 1" "PARM 1" "SCEN 13" "ASST 1" "GSTG 1" "PRTC 1"
    LINK        obc_realfx)
