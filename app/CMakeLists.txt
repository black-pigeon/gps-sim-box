# Imported sources stay byte-identical to reference/source-manifest.json.
set(v radio_vendor)
add_library(gnss-ad9361 STATIC
    ${v}/e200_ad9361_config.c ${v}/e200_radio.c ${v}/fpv_board.c
    ${v}/lib/platform/e200_ad9361_defaults.c
    ${v}/lib/ad9361/ad9361.c ${v}/lib/ad9361/ad9361_api.c
    ${v}/lib/ad9361/ad9361_conv.c ${v}/lib/ad9361/ad9361_util.c
    ${v}/lib/ad9361/axi_adc_core.c ${v}/lib/ad9361/axi_dac_core.c
    ${v}/lib/ad9361/delay.c ${v}/lib/linux_platform/linux_gpio.c
    ${v}/lib/no_os/no_os_gpio.c ${v}/lib/no_os/no_os_spi.c
    ${v}/lib/no_os/no_os_util.c)
target_include_directories(gnss-ad9361 PUBLIC
    ${v}/include ${v}/lib/ad9361 ${v}/lib/no_os ${v}/lib/linux_platform)
target_link_libraries(gnss-ad9361 PUBLIC m)

add_executable(e200-lvds-check ../tools/e200/e200-lvds-check.c)
target_link_libraries(e200-lvds-check PRIVATE gnss-ad9361 gnss-e200-runtime)
target_compile_options(e200-lvds-check PRIVATE -Wall -Wextra -Werror)

target_include_directories(e200-lvds-check PRIVATE ${CMAKE_SOURCE_DIR}/firmware/board/e200/gnss-web)
