cmake_minimum_required(VERSION 3.28)
project(
  rstd
  VERSION 0.1.16
  DESCRIPTION "Rust-like std for C++"
  LANGUAGES C CXX)

if(WIN32
   AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
   AND CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"
   AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
  execute_process(
    COMMAND ${CMAKE_CXX_COMPILER} -rtlib=compiler-rt --print-libgcc-file-name
    RESULT_VARIABLE RSTD_COMPILER_RT_RESULT
    OUTPUT_VARIABLE RSTD_COMPILER_RT_PATH
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT RSTD_COMPILER_RT_RESULT EQUAL 0 OR NOT EXISTS "${RSTD_COMPILER_RT_PATH}")
    message(FATAL_ERROR "Unable to locate the Clang compiler runtime library")
  endif()
  get_filename_component(RSTD_COMPILER_RT_LIBRARY "${RSTD_COMPILER_RT_PATH}" NAME_WLE)
endif()

option(RSTD_USE_ASAN "Build rstd and its consumers with AddressSanitizer" OFF)
option(RSTD_CHECK_INTEGER_OVERFLOW
       "Enable integer overflow checks in non-Debug builds" OFF)
option(RSTD_ENABLE_EXCEPTIONS "Compile rstd and its consumers with C++ exceptions" OFF)
set(RSTD_PANIC_STRATEGY "abort" CACHE STRING "rstd panic strategy")
set_property(CACHE RSTD_PANIC_STRATEGY PROPERTY STRINGS abort unwind)
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
  set(RSTD_CXX_RTTI_OPTION /GR-)
  set(RSTD_CXX_EXCEPTION_OPTION /EHs-c-)
else()
  set(RSTD_CXX_RTTI_OPTION -fno-rtti)
  set(RSTD_CXX_EXCEPTION_OPTION -fno-exceptions)
endif()
if(RSTD_PANIC_STRATEGY STREQUAL "unwind")
  if(NOT RSTD_ENABLE_EXCEPTIONS)
    message(FATAL_ERROR "RSTD_PANIC_STRATEGY=unwind requires RSTD_ENABLE_EXCEPTIONS=ON")
  endif()
  if((NOT UNIX AND NOT WIN32)
     OR CMAKE_SYSTEM_NAME MATCHES "^(Emscripten|WASI)$"
     OR CMAKE_CXX_COMPILER_TARGET MATCHES "^wasm"
     OR CMAKE_SYSTEM_PROCESSOR MATCHES "^wasm")
    message(FATAL_ERROR "rstd panic unwind requires a supported native exception runtime")
  endif()
elseif(NOT RSTD_PANIC_STRATEGY STREQUAL "abort")
  message(FATAL_ERROR "RSTD_PANIC_STRATEGY must be abort or unwind")
endif()
if(RSTD_ENABLE_EXCEPTIONS)
  if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(RSTD_CXX_EXCEPTION_OPTION /EHsc)
  else()
    set(RSTD_CXX_EXCEPTION_OPTION -fexceptions)
  endif()
endif()
set(RSTD_CXX_LANGUAGE_OPTIONS
    "$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${RSTD_CXX_RTTI_OPTION};${RSTD_CXX_EXCEPTION_OPTION}>")
add_compile_options("${RSTD_CXX_LANGUAGE_OPTIONS}")

if(RSTD_USE_ASAN)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    message(FATAL_ERROR "RSTD_USE_ASAN requires Clang or GCC")
  endif()
  add_library(rstd.asan INTERFACE)
  target_compile_options(rstd.asan INTERFACE -fsanitize=address
                                             -fno-omit-frame-pointer)
  target_link_options(rstd.asan INTERFACE -fsanitize=address)
endif()

set(ALL_OPTS
  -Wall
  -Wpedantic
)
set(GNU_OPTS
  -Werror
  -Wno-attributes=clang::lifetimebound
)
set(CLANG_OPTS
  -Wno-gnu-statement-expression
  -Wno-deprecated-declarations
  -fsized-deallocation
)

# CMake builds rstd without Lito's safety plugin.
add_compile_options(
  "$<$<COMPILE_LANG_AND_ID:CXX,Clang,AppleClang>:-Wno-unknown-attributes>"
  "$<$<COMPILE_LANG_AND_ID:OBJCXX,Clang,AppleClang>:-Wno-unknown-attributes>"
)

if(PROJECT_IS_TOP_LEVEL)
  if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 20)
  endif()
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  add_compile_options("$<$<COMPILE_LANG_AND_ID:CXX,GNU>:${GNU_OPTS}>")
  add_compile_options("$<$<COMPILE_LANG_AND_ID:CXX,Clang>:${CLANG_OPTS}>")
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:${ALL_OPTS}>")
endif()

add_subdirectory(src)
