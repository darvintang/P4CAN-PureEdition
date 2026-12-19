#include <stdint.h>
#include "pin_config.h"
#include "esp_hosted_transport_config.h"

extern "C" esp_hosted_transport_err_t __real_esp_hosted_sdio_set_config(
    struct esp_hosted_sdio_config *config);

// Arduino 3.3.12 recreates this configuration inside hostedInit; adjust it there.
extern "C" esp_hosted_transport_err_t __wrap_esp_hosted_sdio_set_config(
    struct esp_hosted_sdio_config *config) {
#if HOSTED_SLAVE_IS_C5
  if (config) config->clock_freq_khz = P4CAN_SDIO_CLK_KHZ;
#endif
  return __real_esp_hosted_sdio_set_config(config);
}
