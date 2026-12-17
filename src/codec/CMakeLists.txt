# --- obccodec: asset formats (element stream, .vdb, .via, scene/asset data) ---
# Qt Core + zlib only; no widgets, no network (specs/format/).
find_package(ZLIB REQUIRED)

add_library(obccodec STATIC
    Bytes.h
    AssetId.cpp        AssetId.h
    ElementStream.cpp  ElementStream.h
    BlockFraming.cpp   BlockFraming.h
    VdbFile.cpp        VdbFile.h
    ViaArchive.cpp     ViaArchive.h
    ViaImport.cpp      ViaImport.h
    SceneData.cpp      SceneData.h
    LiveChannels.cpp   LiveChannels.h
    AssetData.cpp      AssetData.h
    GeometryData.cpp   GeometryData.h
    ClassicFont.cpp    ClassicFont.h
    AssetPackage.cpp   AssetPackage.h
    Describe.cpp       Describe.h
    Verify.cpp         Verify.h
    FbxFile.cpp        FbxFile.h
    FbxWrite.cpp       FbxWrite.h
)
target_include_directories(obccodec PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obccodec PUBLIC Qt6::Core PRIVATE ZLIB::ZLIB)
target_compile_options(obccodec PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

# QImage conversion of image assets (Qt Gui, no widgets).
find_package(Qt6 REQUIRED COMPONENTS Gui)
add_library(obccodecgui STATIC ImageConvert.cpp ImageConvert.h)
target_link_libraries(obccodecgui PUBLIC obccodec Qt6::Gui)
target_compile_options(obccodecgui PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
