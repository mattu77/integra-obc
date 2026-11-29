# The FilterColorBalance plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(FilterColorBalance
    ID          org.integra.obc.filtercolorbalance
    VERSION     1.0.0
    DESCRIPTION "Color Balance shader (a colour stage)"
    CLASSES     SHADER:FilterColorBalance
    SOURCES     FilterColorBalance.cpp FilterColorBalanceParams.h
    ICONS       icons/FilterColorBalance.svg
    STAGES      stages/FilterColorBalance.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1")
