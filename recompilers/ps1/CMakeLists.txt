# The PS1 recompiler's host tools (#81 on). Host builds only: they run on a PC or in CI.
add_executable(ps1_info ps1_info.cpp)
target_link_libraries(ps1_info PRIVATE anqa_ps1_disc anqa_ps1_cpu)
target_compile_options(ps1_info PRIVATE -Wall -Wextra -Werror)
