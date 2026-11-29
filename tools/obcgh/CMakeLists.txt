add_executable(obcgh main.cpp)
target_link_libraries(obcgh PRIVATE obcghasset obccore obccodec Qt6::Core Qt6::Network)
target_compile_options(obcgh PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
