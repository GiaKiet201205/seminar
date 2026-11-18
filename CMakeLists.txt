cmake_minimum_required(VERSION 3.10)

project(PPC-index
LANGUAGES CXX
)

# set libtorch
# add_definitions(-D _GLIBCXX_USE_CXX11_ABI=0)
set(CMAKE_CXX_STANDARD 17)
# find_package(Torch REQUIRED)
# message(STATUS "path=${TORCH_LIBRARIES}")
# message(STATUS "include=${TORCH_INCLUDE_DIR}")
# message(STATUS "flags=${TORCH_CXX_FLAGS}")

# set OGDF
# find_package(OGDF REQUIRED)
# if (NOT OGDF_FOUND)
#     message(FATAL_ERROR "OGDF NOT FOUND")
# endif (NOT OGDF_FOUND)

# Set C++ standard to C++14
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${TORCH_CXX_FLAGS} -std=c++11 -pthread -lrt -march=native -g -O3")


# Add subdirectories
# add_subdirectory(configuration)


add_subdirectory(graph)
# add_subdirectory(graph_decomposition)
# add_subdirectory(index)
# add_subdirectory(model)
# add_subdirectory(nd)
add_subdirectory(utility)
add_subdirectory(src)

include(CTest)
if(BUILD_TESTING)
    find_package(ZLIB REQUIRED)
    add_executable(cycle3_audit scripts/audit_cycle3.cpp)
    target_link_libraries(cycle3_audit PRIVATE ZLIB::ZLIB)
    add_executable(parallel_core_test tests/parallel_core.cpp)
    target_link_libraries(parallel_core_test trifmatch_core)
    add_test(NAME parallel_core COMMAND parallel_core_test)
    add_executable(lazy_pruner_core_test tests/lazy_pruner_core.cpp)
    target_link_libraries(lazy_pruner_core_test trifmatch_core)
    add_test(NAME lazy_pruner_core COMMAND lazy_pruner_core_test)
    set_tests_properties(parallel_core PROPERTIES TIMEOUT 30)
    add_executable(lazy_candidates_test tests/lazy_candidates_core.cpp src/lazy_candidates.cpp)
    target_link_libraries(lazy_candidates_test graph utility)
    add_test(NAME lazy_candidates_core COMMAND lazy_candidates_test)
    add_executable(equivalence_core_test tests/equivalence_core.cpp src/successor_equivalent_cache.cpp)
    target_link_libraries(equivalence_core_test graph utility)
    add_test(NAME equivalence_core COMMAND equivalence_core_test)
    add_executable(directed_graph_test tests/graph_directed.cpp)
    target_include_directories(directed_graph_test PRIVATE ${CMAKE_SOURCE_DIR})
    target_link_libraries(directed_graph_test graph utility)
    add_test(NAME directed_graph_io COMMAND directed_graph_test)
    find_program(PYTHON3_EXECUTABLE python3)
    if(PYTHON3_EXECUTABLE)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test(NAME resource_profile
                COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_resource_profile.py)
        endif()
        add_test(NAME low_memory
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_low_memory.py $<TARGET_FILE:main.o>)
        set_tests_properties(low_memory PROPERTIES TIMEOUT 90)
        add_test(NAME combined_validation_report
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_validation_report.py
                    $<TARGET_FILE:main.o> $<TARGET_FILE:graph_convert> $<TARGET_FILE:cycle3_audit>)
        add_test(NAME independent_cycle3_audit
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_cycle3_audit.py
                    $<TARGET_FILE:cycle3_audit> $<TARGET_FILE:graph_convert>)
        add_test(NAME summary_csv
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_summary_csv.py $<TARGET_FILE:main.o>)
        add_test(NAME parallel_matching
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_parallel_matching.py $<TARGET_FILE:main.o>)
        set_tests_properties(parallel_matching PROPERTIES TIMEOUT 90)
        add_test(NAME lazy_matching
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_lazy_matching.py $<TARGET_FILE:main.o>)
        add_test(NAME lazy_forward_check
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_forward_check.py $<TARGET_FILE:main.o>)
        set_tests_properties(lazy_forward_check PROPERTIES TIMEOUT 90)
        add_test(NAME directed_matching_eager
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_directed.py $<TARGET_FILE:main.o> eager)
        add_test(NAME successor_equivalence
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_successor_equivalence.py $<TARGET_FILE:main.o>)
        add_test(NAME binary_csr_workflow
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_binary_csr.py $<TARGET_FILE:main.o> $<TARGET_FILE:graph_convert>)
        add_test(NAME snap_dataset_download
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_download_datasets.py)
        add_test(NAME snap_file_workflow
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_snap_io.py $<TARGET_FILE:main.o>)
        add_test(NAME directed_matching
            COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_directed.py $<TARGET_FILE:main.o>)
    endif()
endif()
