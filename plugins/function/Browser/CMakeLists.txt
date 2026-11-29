# The Browser plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(Browser
    ID          org.integra.obc.browser
    VERSION     1.0.0
    DESCRIPTION "Browser (web page texture; descriptor and storage only)"
    CLASSES     CONTAINER_FUNCTION:Browser
    SOURCES     Browser.cpp BrowserParams.h
    ICONS       icons/Browser.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
