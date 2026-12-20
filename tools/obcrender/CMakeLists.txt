# The R2 lab-vector replay (v4/testing.md): recipes through the native
# interpreter, so it sits above obcnative (which links obcrender); shared by
# `obcrender r2-probes` and tst_render_v4a.
add_library(obcv4probes STATIC V4Probes.cpp V4Probes.h)
target_include_directories(obcv4probes PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(obcv4probes PUBLIC obcnative obcrender Qt6::Gui)
target_compile_options(obcv4probes PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
# The library target is called obcrender too; the binary is build/tools/obcrender/obcrender.
find_package(Qt6 REQUIRED COMPONENTS Sql) # --store: an OBC Database store read-only (StoreAssets.h)
add_executable(obcrender-tool main.cpp Dumps.cpp Dumps.h StoreAssets.h DocThumbs.cpp DocThumbs.h)
set_target_properties(obcrender-tool PROPERTIES OUTPUT_NAME obcrender)
target_link_libraries(obcrender-tool PRIVATE obcrender obcv4probes Qt6::Gui Qt6::Sql)
target_compile_definitions(obcrender-tool PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs")
target_compile_options(obcrender-tool PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
