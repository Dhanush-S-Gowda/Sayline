# Punctuation and word correction: llama.cpp (MIT) + Flite's pronunciation
# lexicon (BSD-style). No Qt, so any front end can use it.
include(FetchContent)
set(LLAMA_BUILD_COMMON OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
set(_shared ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF)
# For binaries that run on other machines than the one that builds them: one CPU
# back end per instruction set, the best one picked at start (packaging/appimage/).
option(SAYLINE_PORTABLE_CPU "Choose llama.cpp's CPU instructions at run time" OFF)
if(SAYLINE_PORTABLE_CPU)
    set(BUILD_SHARED_LIBS ON)  # ggml loads its back ends only as shared libraries
    set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
    set(GGML_BACKEND_DL ON CACHE BOOL "" FORCE)
    set(GGML_CPU_ALL_VARIANTS ON CACHE BOOL "" FORCE)
endif()
FetchContent_Declare(llama URL https://github.com/ggml-org/llama.cpp/archive/refs/tags/b13759.tar.gz EXCLUDE_FROM_ALL)
FetchContent_Declare(flite URL https://github.com/festvox/flite/archive/6c9f20dc915b17f5619340069889db0aa007fcdc.tar.gz
    SOURCE_SUBDIR none)  # only a few of its files are built, below
# llama.cpp is C++17: under C++20 its u8"" literals become char8_t, which MSVC rejects.
set(_standard ${CMAKE_CXX_STANDARD})
set(CMAKE_CXX_STANDARD 17)
FetchContent_MakeAvailable(llama flite)
set(CMAKE_CXX_STANDARD ${_standard})
set(BUILD_SHARED_LIBS ${_shared})
# b13759 forgets an include here; it compiles upstream only in lucky unity batches.
set(_moshi ${llama_SOURCE_DIR}/src/models/moshi.cpp)
file(READ ${_moshi} _text)
if(NOT _text MATCHES "llama-kv-cache.h")
    file(WRITE ${_moshi} "#include \"llama-kv-cache.h\"\n${_text}")
endif()

file(GLOB flite_sources ${flite_SOURCE_DIR}/src/lexicon/*.c)
foreach(name alloc error endian features file_stdio string tokenstream val val_const wchar)
    list(APPEND flite_sources ${flite_SOURCE_DIR}/src/utils/cst_${name}.c)
endforeach()
add_library(flite-lexicon STATIC EXCLUDE_FROM_ALL flite_types.c ${flite_sources}
    ${flite_SOURCE_DIR}/lang/cmulex/cmu_lex.c ${flite_SOURCE_DIR}/lang/cmulex/cmu_lex_data.c
    ${flite_SOURCE_DIR}/lang/cmulex/cmu_lex_entries.c ${flite_SOURCE_DIR}/lang/cmulex/cmu_lts_model.c
    ${flite_SOURCE_DIR}/lang/cmulex/cmu_lts_rules.c)
target_include_directories(flite-lexicon SYSTEM PUBLIC ${flite_SOURCE_DIR}/include PRIVATE ${flite_SOURCE_DIR}/lang/cmulex)
target_compile_options(flite-lexicon PRIVATE $<$<NOT:$<C_COMPILER_ID:MSVC>>:-w>)

add_library(sayline-engine STATIC lm.cpp gap_search.cpp words.cpp live_formatter.cpp)
target_include_directories(sayline-engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sayline-engine PRIVATE llama flite-lexicon)
# Our sources are UTF-8; MSVC assumes the system code page. PUBLIC: for the tests too.
target_compile_options(sayline-engine PUBLIC $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>)
set_target_properties(sayline-engine PROPERTIES AUTOMOC OFF)
if(SAYLINE_PORTABLE_CPU)
    target_sources(sayline-engine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../packaging/appimage/ggml_backends.cpp)
    # Nothing refers to that file, so name its symbol to keep it in every program.
    target_link_options(sayline-engine INTERFACE LINKER:--undefined=sayline_ggml_backends)
endif()
add_executable(sayline-format cli.cpp)
target_link_libraries(sayline-format PRIVATE sayline-engine)
set_target_properties(sayline-format PROPERTIES AUTOMOC OFF)
