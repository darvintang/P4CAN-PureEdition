"""Verify clock adjustment preserves pins, null handling and driver errors."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class HostedClockTest(unittest.TestCase):
    def test_c5_and_c6(self):
        with tempfile.TemporaryDirectory() as temporary:
            folder = Path(temporary)
            (folder / 'esp_hosted_transport_config.h').write_text('''
#include <stdint.h>
typedef int esp_hosted_transport_err_t;
struct esp_hosted_sdio_config { uint32_t clock_freq_khz; int pin; };
''')
            (folder / 'main.cpp').write_text('''
#include <cassert>
#include "esp_hosted_transport_config.h"
extern "C" int __wrap_esp_hosted_sdio_set_config(esp_hosted_sdio_config *);
static esp_hosted_sdio_config *received;
extern "C" int __real_esp_hosted_sdio_set_config(esp_hosted_sdio_config *config) {
  received = config;
  return -7;
}
int main() {
  esp_hosted_sdio_config config = {40000, 18};
  assert(__wrap_esp_hosted_sdio_set_config(&config) == -7);
  assert(received == &config && config.pin == 18);
  assert(config.clock_freq_khz == (HOSTED_SLAVE_IS_C5 ? 20000 : 40000));
  assert(__wrap_esp_hosted_sdio_set_config(nullptr) == -7 && !received);
}
''')
            for c5 in (0, 1):
                executable = folder / f'test-{c5}'
                subprocess.run([
                    'c++', '-std=c++11', f'-DHOSTED_SLAVE_IS_C5={c5}',
                    '-I', str(folder), str(folder / 'main.cpp'),
                    str(ROOT / 'src/P4-CAN-Universal-v3.29.3/p4_hosted_clock.cpp'),
                    '-o', str(executable),
                ], check=True)
                subprocess.run([str(executable)], check=True)


if __name__ == '__main__':
    unittest.main()
