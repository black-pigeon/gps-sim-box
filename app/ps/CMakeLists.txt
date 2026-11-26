add_executable(gnss-ps verify.c)
target_link_libraries(gnss-ps PRIVATE gnss-navigation)
target_compile_options(gnss-ps PRIVATE -Wall -Wextra -Werror)
