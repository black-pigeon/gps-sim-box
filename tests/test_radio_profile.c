/* Only inspect configuration. Never initialize hardware from host tests. */
#include <assert.h>
#include "e200_ad9361_config.h"
#include "fpv_board.h"
#include "e200_radio.h"

int main(void)
{
    /* Keep a real link dependency on the hardware initializer without
     * executing it. This catches unresolved control-library dependencies. */
    int (*volatile initialize)(struct ad9361_rf_phy **,uint64_t,uint64_t,
        uint32_t,uint32_t,uint32_t,uint32_t,bool)=e200_radio_init;
    assert(initialize != 0);
    const struct fpv_board *board = fpv_board_current();
    assert(board == fpv_board_get(FPV_BOARD_E200));
    fpv_ad9361_config_init(board);
    assert(e200_default_init_param.gpio_resetb.number == 68);
    assert(e200_default_init_param.digital_interface_tune_skip_mode == 0);
    assert(e200_default_init_param.rx_adc_init->base == 0x43c00000u);
    assert(e200_default_init_param.tx_dac_init->base == 0x43c04000u);
    assert(fpv_board_rx_port(board, 1575420000ULL) == 0);
    return 0;
}
