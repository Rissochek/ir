cmake_minimum_required(VERSION 3.20)

project(ir_labs LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-unused-parameter)

add_library(ir_core STATIC
    core/src/text/utf8.cpp
    core/src/text/tokenizer.cpp
    core/src/text/stemmer.cpp
    core/src/index/in_memory_index.cpp
    core/src/index/directories.cpp
    core/src/index/disk_index.cpp
    core/src/index/index_builder.cpp
    core/src/index/norms.cpp
    core/src/corpus/wiki_dump.cpp
    core/src/corpus/corpus_reader.cpp
    core/src/search/query_parser.cpp
    core/src/search/boolean_search.cpp
    core/src/search/tfidf.cpp
    core/src/stats/zipf.cpp
    core/src/stats/zipf_svg.cpp
)
target_include_directories(ir_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core/include)

add_executable(ir_cli
    cli/src/main.cpp
    cli/src/commands.cpp
)
target_link_libraries(ir_cli PRIVATE ir_core)

add_executable(ir_web
    web/src/main.cpp
    web/src/web_server.cpp
)
target_include_directories(ir_web PRIVATE web/include)
target_link_libraries(ir_web PRIVATE ir_core)

add_executable(wiki_category tools/src/wiki_category.cpp)
target_link_libraries(wiki_category PRIVATE ir_core)

add_executable(dump_extract tools/src/dump_extract.cpp)

enable_testing()
add_subdirectory(core/tests)
