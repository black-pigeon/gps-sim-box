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
