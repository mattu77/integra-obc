add_executable(obcctl main.cpp)
target_link_libraries(obcctl PRIVATE obccore obcrender obcpluginhost Qt6::Core Qt6::Network)
