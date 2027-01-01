# ASan + UBSan for the whole Karkas build when KARKAS_SANITIZERS=ON (preset "asan").
if(KARKAS_SANITIZERS)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
    # From GCC 15 on the whole range of a range-for lives as long as the loop (P2718), with GCC 14, which is supported too, only its
    # last value does: `for (auto& x : parse(s).items())` reads what is gone. Here every GCC does as 14, so that ASan sees it.
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag(-fno-range-for-ext-temps KK_RANGE_FOR_AS_GCC14)
    if(KK_RANGE_FOR_AS_GCC14)
      add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-range-for-ext-temps>)
    endif()
  else()
    message(WARNING "karkas: sanitizers are only configured for GCC and Clang")
  endif()
endif()
