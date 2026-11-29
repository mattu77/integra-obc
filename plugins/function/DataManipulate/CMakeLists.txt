# The DataManipulate plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataManipulate
    ID          org.integra.obc.datamanipulate
    VERSION     1.0.0
    DESCRIPTION "DataManipulate (interactive manipulation into data fields)"
    CLASSES     CONTAINER_FUNCTION:DataManipulate
    SOURCES     DataManipulate.cpp DataManipulateParams.h
    ICONS       icons/DataManipulate.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
