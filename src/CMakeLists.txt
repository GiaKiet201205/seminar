set(FILE_SRC
        triangle_counter.cpp
        star_counter.cpp
        lazy_candidates.cpp
        lazy_pruner.cpp
        lazy_enumeration.cpp
        parallel_enumeration.cpp
        preprocessor.cpp
        query_plan_generator.cpp
        trie_encoder.cpp
        successor_equivalent_cache.cpp
        subgraph_enumeration.cpp
        containment_filter.cpp
        candidates_recorder.cpp
)

add_library(trifmatch_core STATIC ${FILE_SRC})
target_link_libraries(trifmatch_core PUBLIC graph nd utility Threads::Threads rt)
add_executable(main.o main.cpp result_file.cpp runtime_metrics.cpp)
target_link_libraries(main.o PRIVATE trifmatch_core)
