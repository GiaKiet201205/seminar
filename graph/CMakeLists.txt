# Add source files for the library
add_library(graph STATIC graph.cpp binary_csr.cpp)
find_package(ZLIB REQUIRED)
target_link_libraries(graph PUBLIC ZLIB::ZLIB)

# Set include directories for the target
target_include_directories(graph PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_executable(graph_convert convert_graph.cpp)
target_link_libraries(graph_convert graph utility)
