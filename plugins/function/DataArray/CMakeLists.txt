# The DataArray plugin module (PDP).
obc_add_plugin(DataArray
    ID          org.integra.obc.dataarray
    VERSION     1.0.0
    DESCRIPTION "DataArray (child objects of a .dp array type)"
    CLASSES     CONTAINER_FUNCTION:DataArray
    SOURCES     DataArray.cpp DataArrayParams.h
    ICONS       icons/DataArray.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1" "DATA 1")
