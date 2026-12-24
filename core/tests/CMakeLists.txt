find_package(GTest REQUIRED)

add_executable(ir_tests
    test_vector.cpp
    test_string_view.cpp
    test_utf8.cpp
    test_tokenizer.cpp
    test_stemmer.cpp
    test_string_map.cpp
    test_in_memory_index.cpp
    test_wiki_dump.cpp
    test_zipf.cpp
    test_disk_index.cpp
    test_query_parser.cpp
    test_boolean_search.cpp
    test_index_builder.cpp
    test_tfidf.cpp
    test_web.cpp
)
add_library(ir_web_core STATIC ${CMAKE_CURRENT_SOURCE_DIR}/../../web/src/web_server.cpp)
target_include_directories(ir_web_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../../web/include)
target_link_libraries(ir_web_core PUBLIC ir_core)

target_link_libraries(ir_tests PRIVATE ir_core ir_web_core GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(ir_tests PROPERTIES TIMEOUT 30)
