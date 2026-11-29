# The DataInterpolate plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataInterpolate
    ID          org.integra.obc.datainterpolate
    VERSION     1.0.0
    DESCRIPTION "DataInterpolate (a scaled data field)"
    CLASSES     CONTAINER_FUNCTION:DataInterpolate
    SOURCES     DataInterpolate.cpp DataInterpolateParams.h
    ICONS       icons/DataInterpolate.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
