set(RSTD_NOSTD_SOURCES)
if(NOT RSTD_USE_ASAN)
  list(APPEND RSTD_NOSTD_SOURCES new.cpp)
endif()

add_library(rstd.nostd STATIC cxa.cpp glibcxx.cpp ${RSTD_NOSTD_SOURCES})

target_compile_features(rstd.nostd PUBLIC cxx_std_20)
target_link_options(rstd.nostd INTERFACE
  "$<$<LINK_LANG_AND_ID:CXX,Clang,AppleClang>:-nostdlib++>")
if(RSTD_USE_ASAN)
  target_link_libraries(rstd.nostd PRIVATE rstd.asan)
endif()
