// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*DataImport; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::DataImport {

constexpr const char *Name = "DataImport";
constexpr const char *DisplayName = "Data Import";
constexpr const char *Folder = "VisualDataTools";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_File,
    P_Sheet,
    P_Column,
    P_AreaInput,
    P_ColumnInput,
    P_RowInput,
    P_DataDelim,
    P_ColumnDelim,
    P_SharedMem,
    P_Key,
    P_GetIt,
    P_Result,
    ParamCount = 12
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::fileParam("File", "File", "C:\\ProgramData\\vizrt\\VizEngine\\", "*.*"),
            obc::stringParam("Sheet", "Table / Sheet", "", 40, 500, ""),
            obc::stringParam("Column", "Column(,Col...)", "", 40, 500, ""),
            obc::stringParam("AreaInput", "Area Input", "", 40, 500, ""),
            obc::stringParam("ColumnInput", "Column Input", "", 40, 500, ""),
            obc::stringParam("RowInput", "Row Input", "", 40, 500, ""),
            obc::stringParam("DataDelim", "Data Delim.", "", 40, 500, ""),
            obc::stringParam("ColumnDelim", "Column Delim.", "", 40, 500, ""),
            obc::radioParam("SharedMem", "Shared Mem.", 3, {" Scene ", " Global ", " Distributed ", " Inactive "}),
            obc::stringParam("Key", "Key", "default_key", 40, 100, ""),
            obc::buttonParam("GetIt", "  GetIt  "),
            obc::textParam("Result", "", "", 350, 150),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataImport
