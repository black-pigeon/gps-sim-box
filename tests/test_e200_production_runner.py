"""Run the production shell preflight with filesystem and command fixtures."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest


RUNNER = Path(__file__).resolve().parents[1] / 'firmware/board/e200/gnss-web/production/tx-runner'


class ProductionRunnerTest(unittest.TestCase):
    def test_unavailable_clock_does_not_block_radio_setup(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def write(name, content, executable=False):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(content)
                if executable:
                    path.chmod(0o755)

            write('etc/e200-gnss-web12-shielded-floor.conf', '30000\n')
            write('sys/class/fpga_manager/fpga0/state', 'operating\n')
            write('sys/firmware/devicetree/base/amba_pl/axi_ad9361@43c00000/status', 'disabled\0')
            write('sys/class/gpio/gpiochip0/label', 'zynq_gpio\n')
            write('sys/class/gpio/gpiochip0/ngpio', '118\n')
            write('sys/class/gpio/gpiochip0/base', '900\n')
            spi = root / 'sys/firmware/devicetree/base/axi/spi@e0006000'
            spi.mkdir(parents=True)
            spi_link = root / 'sys/class/spi_master/spi0/device/of_node'
            spi_link.parent.mkdir(parents=True)
            spi_link.symlink_to(spi)
            (root / 'run').mkdir()
            write('usr/lib/e200-gnss-web/gnss-ps-diag', '''#!/bin/sh
case "$1" in
    check-nav-profile) echo 'A/B navigation shell verified: 0x474e010c, capacity=12' ;;
    status-v4) echo 'E200 v4 STATUS: state=IDLE pending=0 committed=0 sample=0 iq=00000000 clipped=0' ;;
    *) exit 1 ;;
esac
''', True)
            write('bin/uname', '#!/bin/sh\necho 5.15.0-xilinx\n', True)
            write('bin/devmem', '#!/bin/sh\necho clock_read\nexit 1\n', True)
            write('bin/awk', '#!/bin/sh\nexit 0\n', True)
            write('bin/mkdir', '#!/bin/sh\necho reached_radio_setup\nexit 1\n', True)
            script = re.sub(r'(?<![\w$])/(?:sys|dev|etc|run|usr/lib)(?=/)',
                            lambda match: str(root) + match[0], RUNNER.read_text())
            # Keep /dev/null redirections usable in the test process.
            script = script.replace(f'{root}/dev/null', '/dev/null')
            result = subprocess.run(['/bin/sh', '-c', script, 'tx-runner', '0', '65000', '31', '121', '0'],
                                    capture_output=True, text=True, timeout=5,
                                    env={**os.environ, 'PATH': f'{root}/bin:/usr/bin:/bin'})
            self.assertNotIn('clock_read', result.stdout)
            self.assertIn('reached_radio_setup', result.stdout, result.stderr)
