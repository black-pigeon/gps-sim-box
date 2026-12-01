import json
from pathlib import Path
import socket
import subprocess
import sys
import time
import unittest
from urllib.error import HTTPError, URLError
from urllib.request import ProxyHandler, build_opener


urlopen = build_opener(ProxyHandler({})).open


MONITOR = Path(__file__).resolve().parents[1] / 'tools/e316/gps-monitor.py'
DEVICE = '/dev/ttyPS1'


class Monitor(unittest.TestCase):
    def setUp(self):
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            port = listener.getsockname()[1]
        self.url = f'http://127.0.0.1:{port}'
        self.child = subprocess.Popen([sys.executable, str(MONITOR), '--port', str(port),
                                       '--stale-after', '1'], stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.addCleanup(self.stop)
        self.wait(lambda s: s['stream'] == 'waiting')

    def stop(self):
        self.child.terminate()
        self.child.communicate(timeout=3)

    def wait(self, predicate):
        latest = None
        for _ in range(125):
            try:
                with urlopen(self.url + '/api/status', timeout=1) as response:
                    latest = json.load(response)
                if predicate(latest):
                    return latest
            except URLError:
                if self.child.poll() is not None:
                    self.fail(self.child.stderr.read().decode())
            time.sleep(.02)
        self.fail(f'State did not arrive: {latest!r}')

    def send(self, *records):
        for record in records:
            self.child.stdin.write((json.dumps(record)+'\n').encode())
        self.child.stdin.flush()

    def test_valid_coordinates_then_new_epoch_then_fix_lost(self):
        epoch = '2022-01-01T00:15:39Z'
        self.send(dict(device='/dev/ttyPS0', mode=3, lat=1, lon=1, **{'class': 'TPV'}),
                  dict(device=DEVICE, mode=3, time=epoch, lat=-30.0, lon=30.0, **{'class': 'TPV'}),
                  dict(device=DEVICE, mode=3, time=epoch, altHAE=-15.236, **{'class': 'TPV'}))
        current = self.wait(lambda s: (s['tpv'] or {}).get('altHAE') == -15.236)
        self.assertEqual(current['tpv']['lat'], -30.0)
        self.assertEqual(current['tpv']['time'], epoch)
        self.assertEqual(current['stream'], 'live')
        self.send(dict(device=DEVICE, mode=3, time='2022-01-01T00:15:40Z', **{'class': 'TPV'}))
        current = self.wait(lambda s: (s['tpv'] or {}).get('time', '').endswith('40Z'))
        self.assertNotIn('lat', current['tpv'])
        self.send(dict(device=DEVICE, mode=1, lat=-30.0, lon=30.0, **{'class': 'TPV'}))
        current = self.wait(lambda s: (s['tpv'] or {}).get('mode') == 1)
        self.assertNotIn('lat', current['tpv'])

    def test_independent_satellite_age_and_disconnect(self):
        self.send(dict(device=DEVICE, mode=3, lat=0, lon=0, **{'class': 'TPV'}),
                  dict(device=DEVICE, nSat=2, uSat=1, satellites=[
                      dict(gnssid=0, svid=3, az=251, el=23, ss=41, used=True),
                      dict(gnssid=0, svid=7, az=0, el=-91, ss=0, used=False)], **{'class': 'SKY'}))
        current = self.wait(lambda s: s['sky'] is not None)
        self.assertEqual(current['sky']['uSat'], 1)
        self.assertNotIn('el', current['sky']['satellites'][1])
        time.sleep(.62)
        self.send(dict(device=DEVICE, mode=3, lat=0, lon=0, **{'class': 'TPV'}))
        current = self.wait(lambda s: s['sky_stale'])
        self.assertFalse(current['tpv_stale'])
        self.assertEqual(current['stream'], 'live')
        self.child.stdin.close()
        self.child.stdin = None
        self.assertEqual(self.wait(lambda s: s['stream'] == 'ended')['stream'], 'ended')

    def test_foreign_device_and_oversized_input_do_not_create_a_fix(self):
        self.send(dict(device='/dev/ttyPS0', mode=3, lat=10, lon=20, **{'class': 'TPV'}))
        valid = json.dumps(dict(device=DEVICE, mode=3, lat=10, lon=20, **{'class': 'TPV'})).encode()
        self.child.stdin.write(b' ' * 70_000 + valid + b'\n')
        self.send(dict(device=DEVICE, nSat=0, uSat=0, **{'class': 'SKY'}))
        current = self.wait(lambda s: s['sky'] is not None)
        self.assertIsNone(current['tpv'])
        self.assertEqual(current['sky']['nSat'], 0)

    def test_unknown_ublox_geometry_keeps_signal_but_not_placeholder_azimuth(self):
        self.send(dict(device=DEVICE, nSat=4, uSat=0, satellites=[
            dict(gnssid=0, svid=3, az=0, ss=51, used=False),
            dict(gnssid=0, svid=4, az=0, el=-91, ss=51, used=False),
            dict(gnssid=0, svid=16, az=0, el=0, ss=50, used=False),
            dict(gnssid=0, svid=25, az=124, el=31, ss=50, used=False),
        ], **{'class': 'SKY'}))
        sats = self.wait(lambda s: s['sky'] is not None)['sky']['satellites']
        for sat in sats[:2]:
            self.assertNotIn('az', sat)
            self.assertNotIn('el', sat)
            self.assertEqual(sat['ss'], 51)
        self.assertEqual([(sat['az'], sat['el']) for sat in sats[2:]], [(0, 0), (124, 31)])

    def test_sky_dop_only_is_not_a_zero_satellite_report(self):
        self.send(dict(device=DEVICE, mode=3, lat=-30, lon=30, **{'class': 'TPV'}),
                  dict(device=DEVICE, pdop=1.62, **{'class': 'SKY'}))
        current = self.wait(lambda s: s['sky'] is not None)
        self.assertFalse(current['sky_stale'])
        self.assertEqual(current['sky']['pdop'], 1.62)
        self.assertNotIn('nSat', current['sky'])
        self.assertNotIn('uSat', current['sky'])
        self.assertEqual(current['sky']['satellite_detail'], 'unreported')
        self.send(dict(device=DEVICE, pdop=1.63, nSat=0, uSat=0, **{'class': 'SKY'}))
        current = self.wait(lambda s: (s['sky'] or {}).get('pdop') == 1.63)
        self.assertEqual(current['sky']['nSat'], 0)
        self.assertEqual(current['sky']['uSat'], 0)
        self.assertEqual(current['sky']['satellite_detail'], 'empty')
        self.assertEqual(current['tpv']['mode'], 3)
        self.send(dict(device=DEVICE, pdop=1.64, nSat=8, uSat=8, **{'class': 'SKY'}))
        current = self.wait(lambda s: (s['sky'] or {}).get('pdop') == 1.64)
        self.assertEqual(current['sky']['uSat'], 8)
        self.assertEqual(current['sky']['satellite_detail'], 'unreported')

    def test_sky_dop_update_keeps_satellite_details_only_for_same_epoch(self):
        epoch = '2022-01-01T00:15:09.000Z'
        newer = '2022-01-01T00:15:10.000Z'
        sat = dict(svid=26, gnssid=0, used=True, ss=38)
        self.send(dict(device=DEVICE, time=epoch, satellites=[sat], **{'class': 'SKY'}),
                  dict(device=DEVICE, time=epoch, pdop=1.63, **{'class': 'SKY'}))
        sky = self.wait(lambda s: (s['sky'] or {}).get('pdop') == 1.63)['sky']
        self.assertEqual(sky['satellite_detail'], 'available')
        self.assertEqual(sky['satellites'], [sat])
        self.assertEqual((sky['uSat'], sky['nSat']), (1, 1))
        self.send(dict(device=DEVICE, time=epoch, pdop=1.64, nSat=0, uSat=0, **{'class': 'SKY'}))
        sky = self.wait(lambda s: (s['sky'] or {}).get('pdop') == 1.64)['sky']
        self.assertEqual(sky['satellite_detail'], 'empty')
        self.assertEqual(sky['satellites'], [])
        self.send(dict(device=DEVICE, time=epoch, satellites=[sat], **{'class': 'SKY'}),
                  dict(device=DEVICE, time=newer, pdop=1.65, **{'class': 'SKY'}))
        sky = self.wait(lambda s: (s['sky'] or {}).get('pdop') == 1.65)['sky']
        self.assertEqual(sky['satellite_detail'], 'unreported')
        self.assertNotIn('uSat', sky)

    def test_only_explicit_local_read_routes(self):
        with urlopen(self.url, timeout=1) as response:
            self.assertIn('E316 GNSS', response.read().decode())
            self.assertIn('no-store', response.headers['Cache-Control'])
        with self.assertRaises(HTTPError) as bad:
            urlopen(self.url + '/../../../etc/passwd', timeout=1)
        self.assertEqual(bad.exception.code, 404)


if __name__ == '__main__':
    unittest.main()
