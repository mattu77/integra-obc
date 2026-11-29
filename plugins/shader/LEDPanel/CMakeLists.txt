# The LEDPanel plugin module (PB4G§2.14).
obc_add_plugin(LEDPanel
    ID          org.integra.obc.ledpanel
    VERSION     1.0.0
    DESCRIPTION "LED panel shader (the texture as a dot matrix)"
    CLASSES     SHADER:LEDPanel
    SOURCES     LEDPanel.cpp LEDPanelParams.h
    ICONS       icons/LEDPanel.svg
    STAGES      stages/LEDPanel.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
