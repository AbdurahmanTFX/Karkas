# Shared test support: doctest main, fixture paths, temporary directories. The other headers here are for the tests of blocks
# that know the libraries they name.
add_library(kk_test_support STATIC main.cpp support.cpp)
target_include_directories(kk_test_support PUBLIC include)
target_link_libraries(kk_test_support PUBLIC doctest::doctest)
target_compile_features(kk_test_support PUBLIC cxx_std_23)
target_compile_definitions(kk_test_support PUBLIC
  KK_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
  KK_TEST_TMP="${PROJECT_BINARY_DIR}/test_tmp"
  KK_DOCTEST_INCLUDE_DIR="${KK_DOCTEST_INCLUDE_DIR}")

# The agents without a network: a model that answers from a script, a build that is faked.
add_library(kk_test_agents STATIC scripted.cpp)
target_link_libraries(kk_test_agents
  PUBLIC kk_test_support kk_agents_types kk_build_testing kk_project_config nlohmann_json::nlohmann_json
  PRIVATE fmt::fmt)
