# The test runtime (#39): libanqa_runtime_test.so, platform "test". Like every runtime it
# builds against host/include only and never links anqa_host. Linux and Android.
add_library(anqa_runtime_test MODULE test_plugin.cpp)
target_include_directories(anqa_runtime_test PRIVATE ${CMAKE_SOURCE_DIR}/host/include)
target_compile_options(anqa_runtime_test PRIVATE -Wall -Wextra -Werror)
set_target_properties(anqa_runtime_test PROPERTIES CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)  # only rt_get_plugin (RT_EXPORT)
