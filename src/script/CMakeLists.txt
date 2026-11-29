# --- obcscript: the VizScript compiler, VM and host (specs/script/) -------------
# Qt Core only and no dependency on obcnative: the engine side is reached
# through ScriptModel (VR§11), so tools and tests can host it with any model.
add_library(obcscript STATIC
    Value.cpp       Value.h
    Types.cpp       Types.h
    Format.cpp      Format.h
    Lexer.cpp       Lexer.h
    Program.h
    Nodes.cpp       Nodes.h
    Bytecode.cpp    Bytecode.h
    Builtins.cpp    Builtins.h
    Compiler.cpp    Compiler.h
    ScriptModel.h
    Host.cpp        Host.h
    obcscript.qrc
)
set_target_properties(obcscript PROPERTIES AUTORCC ON)
target_include_directories(obcscript PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcscript PUBLIC Qt6::Core)
target_compile_options(obcscript PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
