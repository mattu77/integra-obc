# The DataPool plugin module (PDP).
obc_add_plugin(DataPool
    ID          org.integra.obc.datapool
    VERSION     1.0.0
    DESCRIPTION "DataPool scene plugin (the front end of the scene's data fields)"
    CLASSES     SCENE_FUNCTION:DataPool
    SOURCES     DataPool.cpp DataPoolParams.h
    ICONS       icons/DataPool.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
