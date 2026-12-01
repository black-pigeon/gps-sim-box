"""Direct CGI contract on the host (the injected mailbox runner is not hardware)."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
WEB = ROOT / 'firmware/board/e200/gnss-web'
HOST = '192.168.3.122:8080'
GOOD = b'31.23,121.47,0,1'


class DigitalCgiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = Path(cls.temp.name) / 'run'
        stub = Path(cls.temp.name) / 'stub.c'
        stub.write_text(r'''
#include <math.h>
#include <stdlib.h>
#include "digital.h"
int web_digital_profile(void) { return getenv("UNSUPPORTED") == NULL; }
int web_digital_run(double lat, double lon, double height, unsigned seconds,
                    struct web_result *r) {
    if (fabs(lat-31.23) > 0.00001 || fabs(lon-121.47) > 0.00001 || height || seconds != 1) return 1;
    if (getenv("FAILED")) { r->armed=1; r->frames=3; return 1; }
    if (getenv("NO_EVIDENCE")) return 0;
    if (getenv("NO_CLEANUP")) { r->armed=1; r->frames=10; r->samples=7680000; r->saw_iq=1; return 0; }
    r->cleanup=1; r->counters_valid=1; r->terminal=2;
    r->armed=1; r->frames=10; r->samples=7680000; r->saw_iq=1;
    return 0;
}
''')
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', WEB,
                        WEB / 'digital-cgi.c', stub, '-lm', '-o', cls.binary], check=True)

    def call(self, body=GOOD, **overrides):
        env = dict(REQUEST_METHOD='POST', CONTENT_TYPE='application/vnd.e200.scene',
                   CONTENT_LENGTH=str(len(body)), HTTP_HOST=HOST, HTTP_ORIGIN=f'http://{HOST}',
                   SCRIPT_NAME='/cgi-bin/digital', PATH_INFO='', QUERY_STRING='')
        env.update(overrides)
        out = subprocess.run([self.binary], env=env, input=body, capture_output=True, check=True, timeout=3).stdout
        header, payload = out.split(b'\r\n\r\n', 1)
        headers = dict(line.split(b': ', 1) for line in header.split(b'\r\n'))
        self.assertIn(b'Content-Length', headers, 'browser must not have to wait for connection EOF')
        self.assertEqual(int(headers[b'Content-Length']), len(payload))
        self.assertEqual(headers.get(b'Connection'), b'close')
        return int(header.split()[1]), json.loads(payload)

    def test_returns_request_bound_board_evidence(self):
        status, data = self.call()
        self.assertEqual(status, 200)
        self.assertEqual(data['state'], 'done')
        self.assertEqual(data['samples'], 7680000)
        self.assertEqual(data['frames'], 10)
        self.assertEqual(data['expected_frames'], 10)
        self.assertEqual(data['fpga_state'], 'done')
        self.assertEqual(data['cleanup'], 'idle')
        self.assertTrue(data['counters_valid'])
        self.assertTrue(data['nonzero_iq'])
        self.assertEqual(len(data['run_id']), 16)
        self.assertNotEqual(data['run_id'], self.call()[1]['run_id'])

    def test_rejects_invalid_or_cross_origin_requests(self):
        for request, code in (({'REQUEST_METHOD': 'PUT'}, 405), ({'HTTP_ORIGIN': 'http://elsewhere'}, 403),
                              ({'HTTP_HOST': 'rebinding.test', 'HTTP_ORIGIN': 'http://rebinding.test'}, 403),
                              ({'CONTENT_TYPE': 'text/plain'}, 415), ({'CONTENT_LENGTH': '0'}, 400),
                              ({'PATH_INFO': '/extra'}, 404), ({'CONTENT_LENGTH': '1234567'}, 400)):
            self.assertEqual(self.call(**request)[0], code, request)
        for body in (b'31.23,121.47,0,0', b'91,0,0,1', b'0,0,nan,1', b'0,0,0,61', b'0,0,0,1\nmore', b'0,0,0,1\x00'):
            self.assertEqual(self.call(body)[0], 400, body)

    def test_get_checks_only_profile(self):
        self.assertEqual(self.call(REQUEST_METHOD='GET')[1], {'state': 'ready'})
        self.assertEqual(self.call(REQUEST_METHOD='GET', UNSUPPORTED='1')[1], {'state': 'unsupported'})

    def test_no_fake_success(self):
        self.assertEqual(self.call(UNSUPPORTED='1')[1]['state'], 'unsupported')
        self.assertEqual(self.call(FAILED='1')[1]['frames'], 3)
        self.assertEqual(self.call(NO_EVIDENCE='1')[1]['state'], 'failed')
        self.assertEqual(self.call(NO_CLEANUP='1')[1]['state'], 'failed')


if __name__ == '__main__':
    unittest.main()
