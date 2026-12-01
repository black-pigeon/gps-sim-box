"""Browser smoke test for the board page, served by the packaged httpd."""
import json
import os
import unittest
from pathlib import Path
from urllib.error import HTTPError
from urllib.request import Request, urlopen


@unittest.skipUnless(os.environ.get('E200_WEB_TEST_URL'), 'requires a running board web server')
class RootfsWebTest(unittest.TestCase):
    def test_configuration_workflow_only_loads_capability(self):
        from playwright.sync_api import expect, sync_playwright

        url = os.environ.get('E200_WEB_TEST_URL', 'http://127.0.0.1:8080/')
        with sync_playwright() as pw:
            browser = pw.chromium.launch(channel='chrome', args=['--no-proxy-server'])
            page = browser.new_page(viewport={'width': 375, 'height': 740}, accept_downloads=True)
            page.set_default_timeout(5000)
            requests = []
            errors = []
            page.on('request', lambda req: requests.append((req.method, req.url)))
            page.on('pageerror', lambda error: errors.append(str(error)))
            response = page.goto(url)
            self.assertEqual(response.status, 200)
            self.assertNotIn('www-authenticate', response.headers)
            self.assertLessEqual(page.locator('body').evaluate('(el) => el.scrollWidth'), 375)
            if os.environ.get('E200_WEB_EXPECT_INSECURE') == '1':
                self.assertFalse(page.evaluate('isSecureContext'))
            tx = page.locator('[name="attenuation_db"]')
            self.assertEqual(tx.input_value(), '60')
            for value in ('0', '78', '60.1', '78.01', '-0.01'):
                with self.subTest(attenuation=value):
                    tx.fill(value)
                    self.assertEqual(tx.evaluate('(el) => el.checkValidity()'), value in ('0', '78'))
            page.locator('[name="lat"]').fill('31.23')
            page.locator('[name="lon"]').fill('121.47')
            page.get_by_role('button', name='保存到浏览器').click()
            self.assertEqual(page.evaluate('localStorage.length'), 0)

            page.locator('[name="epoch"]').fill('2026-11-28T04:05:06')
            tx.fill('60.25')
            page.get_by_role('button', name='保存到浏览器').click()
            self.assertIn('已保存', page.get_by_role('status').inner_text())
            page.reload()
            self.assertEqual(tx.input_value(), '60.25')
            with page.expect_download() as event:
                page.get_by_role('button', name='导出 JSON').click()
            self.assertEqual(event.value.suggested_filename, 'e200-gnss-scene.json')
            config = json.loads(Path(event.value.path()).read_text())
            self.assertEqual(config, {
                'schema': 'e200-gnss-scene-v1', 'signal': 'gps-l1-ca', 'mode': 'static',
                'lat': 31.23, 'lon': 121.47, 'height_m': 0, 'epoch': '2026-11-28T04:05:06Z',
                'duration_s': 120, 'attenuation_db': 60.25,
            })
            self.assertEqual(errors, [])
            self.assertTrue(all(method == 'GET' and target in (url, url + 'cgi-bin/digital', url + 'cgi-bin/tx', url + 'tx.js', url + 'coastline.svg')
                                for method, target in requests), requests)

            denied = browser.new_context()
            denied.add_init_script("Object.defineProperty(window, 'localStorage', {get() {throw Error('disabled')}})")
            no_storage = denied.new_page()
            no_storage.goto(url)
            no_storage.locator('[name="lat"]').fill('31.23')
            no_storage.locator('[name="lon"]').fill('121.47')
            no_storage.get_by_role('button', name='保存到浏览器').click()
            self.assertIn('无法保存', no_storage.get_by_role('status').inner_text())
            with no_storage.expect_download():
                no_storage.get_by_role('button', name='导出 JSON').click()
            browser.close()

    def test_waits_for_hardware_and_keeps_result_bound_to_submitted_values(self):
        from playwright.sync_api import expect, sync_playwright

        url = os.environ['E200_WEB_TEST_URL']
        with sync_playwright() as pw:
            browser = pw.chromium.launch(channel='chrome', args=['--no-proxy-server'])
            page = browser.new_page()
            page.set_default_timeout(2500)
            seen = []

            def ready(route):
                seen.append(route.request)
                if route.request.method == 'GET':
                    route.fulfill(json={'state': 'ready'})
                else:
                    route.fulfill(json={
                        'state': 'done', 'run_id': 'example', 'lat': 31.23, 'lon': 121.47,
                        'height_m': 0, 'duration_s': 1, 'armed': True, 'fpga_state': 'done',
                        'cleanup': 'idle', 'counters_valid': True, 'frames': 10, 'expected_frames': 10,
                        'samples': 7680000, 'expected_samples': 7680000, 'clipped': 0, 'nonzero_iq': True,
                    })

            page.route('**/cgi-bin/digital', ready)
            page.goto(url)
            page.locator('[name="lat"]').fill('31.23')
            page.locator('[name="lon"]').fill('121.47')
            page.locator('[name="duration_s"]').fill('1')
            page.get_by_role('button', name='运行 FPGA 数字验证').click()
            result = page.locator('#digital-report')
            expect(page.locator('#digital-report')).to_contain_text('数字验证通过')
            self.assertIn('7,680,000', result.inner_text())
            self.assertEqual([r.method for r in seen], ['GET', 'POST'])
            self.assertEqual(seen[-1].post_data, '31.23,121.47,0,1')
            page.locator('[name="lat"]').fill('32')
            self.assertIn('31.23', result.inner_text())
            self.assertIn('上次运行', result.inner_text())
            browser.close()

    def test_track_page_generates_ordered_waypoints_without_accessing_hardware(self):
        from playwright.sync_api import expect, sync_playwright

        url = os.environ['E200_WEB_TEST_URL']
        with sync_playwright() as pw:
            browser = pw.chromium.launch(channel='chrome', args=['--no-proxy-server'])
            page = browser.new_page(viewport={'width': 420, 'height': 850})
            page.set_default_timeout(3500)
            submitted = []
            board = {'state': 'idle', 'link_enabled': True, 'min_attenuation_mdb': 60000}

            def tx(route):
                r = route.request
                if r.method == 'POST':
                    submitted.append(r.post_data)
                    if r.post_data.startswith('stop,'):
                        board.update(state='stopped', cleanup='confirmed')
                    else:
                        parts = r.post_data.split(',')
                        board.update(state='running', run_id='0123456789abcdef', mode='track', points=2,
                                     duration_s=120, lat=float(parts[3]), lon=float(parts[4]),
                                     end_lat=float(parts[6]), end_lon=float(parts[7]), attenuation_mdb=60000,
                                     attenuation_readback_mdb=60000, armed=True, drained=False, cleanup='pending')
                route.fulfill(json=board)

            page.route('**/cgi-bin/tx', tx)
            page.goto(url)
            page.select_option('#tx-mode', 'track')
            page.locator('[name=lat]').fill('-33.8688')
            page.locator('[name=lon]').fill('151.2093')
            page.locator('#map-center').click()
            picture = page.locator('#track-map')
            size = picture.bounding_box()
            picture.click(position={'x': size['width'] * .47, 'y': size['height'] * .48})
            picture.click(position={'x': size['width'] * .53, 'y': size['height'] * .53})
            self.assertEqual(page.locator('#track-points li').count(), 2)
            self.assertEqual(submitted, [])
            page.locator('#tx-start').click()
            expect(page.locator('#tx-report')).to_contain_text('已确认开始发送')
            body = submitted[0].split(',')
            self.assertEqual(body[:3], ['track', '120', '60000'])
            self.assertEqual(len(body), 9)
            self.assertLess(abs(float(body[3]) + 33.8688), .001)
            self.assertLess(float(body[4]), float(body[7]))
            page.locator('#tx-stop').click()
            expect(page.locator('#tx-report')).to_contain_text('发送已停止')
            self.assertEqual(submitted[1], 'stop,0123456789abcdef')
            browser.close()

    def test_no_receiver_or_write_endpoints(self):
        url = os.environ.get('E200_WEB_TEST_URL', 'http://127.0.0.1:8080/')
        for path in ('api/start', 'cgi-bin/start'):
            with self.subTest(path=path):
                with self.assertRaises(HTTPError) as caught:
                    urlopen(url + path, timeout=5)
                self.assertEqual(caught.exception.code, 404)
        with self.assertRaises(HTTPError):
            urlopen(Request(url, method='POST', data=b'{}'), timeout=5)


if __name__ == '__main__':
    unittest.main()
