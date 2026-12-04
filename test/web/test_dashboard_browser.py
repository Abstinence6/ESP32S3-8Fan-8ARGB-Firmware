"""Run the actual embedded page in Chromium against a loopback HTTP fixture."""
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
from threading import Thread
import unittest

from playwright.sync_api import expect, sync_playwright


PAGE = Path(__file__).resolve().parents[2].joinpath('include', 'WebDashboardPage.h')


@contextmanager
def dashboard_fixture():
    html = PAGE.read_text(encoding='utf-8').split('R"WEBPAGE(', 1)[1].split(')WEBPAGE"', 1)[0]
    state = {
        'release': 'browser-test', 'uptime': 42,
        'fans': [dict(available=i != 3, fault=i in (1, 4, 5), resetAllowed=i in (1, 5),
                      pwm=100, rpm=None, temp=None, mode='auto') for i in range(1, 9)],
        'lights': [dict(available=True, mode='OFF', brightness=64, pattern=1, group=0)],
        'groups': [dict(configured=True, mask=3, pattern=2, brightness=64, speed=2)],
        'faultHistory': [dict(channel=1, code=1, uptime=34)],
    }
    requests = []
    fixture = {'state': state, 'requests': requests, 'online': True}

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format, *args):
            pass

        def send_body(self, status, data, mime='application/json'):
            body = data.encode('utf-8') if isinstance(data, str) else json.dumps(data).encode()
            self.send_response(status)
            self.send_header('Content-Type', mime)
            self.send_header('Content-Length', str(len(body)))
            self.send_header('Referrer-Policy', 'no-referrer')
            self.send_header('Content-Security-Policy', "default-src 'none'; script-src 'unsafe-inline'; "
                             "style-src 'unsafe-inline'; connect-src 'self'; base-uri 'none'; frame-ancestors 'none'")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path == '/':
                return self.send_body(200, html, 'text/html; charset=utf-8')
            if self.path == '/api/state':
                return self.send_body(200, state) if fixture['online'] else self.send_body(503, {})
            self.send_body(404, {})

        def do_POST(self):
            body = self.rfile.read(int(self.headers['Content-Length'])).decode()
            if self.path == '/api/meta':
                return self.send_body(200, 'META STATE 0 0', 'text/plain')
            requests.append((self.path, body, self.headers.get('Origin'), self.headers.get('X-FanARGB-Local')))
            if self.path == '/api/action' and body == 'light/1/set=RAINBOW':
                state['lights'][0]['mode'] = 'RAINBOW'
                return self.send_body(200, {'ok': True})
            match = re.fullmatch(r'channel=([1-8])&confirm=1', body)
            if self.path != '/api/fault/reset' or not match:
                return self.send_body(400, {})
            if self.headers.get('Origin') != fixture['origin'] or self.headers.get('X-FanARGB-Local') != '1':
                return self.send_body(403, {})
            channel = int(match[1])
            if fixture.get('reject_reset'):
                return self.send_body(409, {'error': 'not_faulted'})
            if channel == 1:
                state['fans'][0].update(fault=False, resetAllowed=False)
            # For channel 5, deliberately keep the latch set in the GET fixture.
            self.send_body(200, dict(ok=True, channel=channel, fault=False, pwm=100))

    with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            fixture['origin'] = f'http://127.0.0.1:{server.server_port}'
            yield fixture
        finally:
            server.shutdown()
            thread.join()


class DashboardBrowserTests(unittest.TestCase):
    def test_navigation_confirmation_readback_and_connection_loss(self):
        with dashboard_fixture() as fixture, sync_playwright() as playwright:
            browser = playwright.chromium.launch()
            page = browser.new_page(viewport={'width': 360, 'height': 760})
            page_errors = []
            page.on('pageerror', lambda error: page_errors.append(str(error)))
            page.goto(fixture['origin'])
            expect(page.locator('#coolPage')).to_be_visible()
            expect(page.locator('#rpm1')).to_have_text('— об/хв')
            page.locator('#lightTab').click()
            expect(page.locator('#lightPage')).to_be_visible()
            expect(page.locator('#g1')).to_contain_text('ARGB 1, 2')
            # Actions share the request loop with state/meta; wait for a settled poll.
            page.wait_for_function('!busy')
            page.get_by_role('button', name='Веселка').click()
            expect(page.locator('#l1')).to_contain_text('RAINBOW')
            page.locator('#settingsTab').click()
            page.locator('#firmTab').click()
            expect(page.locator('#firmPage')).to_contain_text('Оновлення з браузера недоступне')
            expect(page.locator('#installedVersion')).to_contain_text('browser-test')
            page.locator('#caseTab').click()
            expect(page.locator('#layoutPage')).to_be_visible()
            expect(page.locator('#createMeta')).to_be_visible()
            page.locator('#faultShortcut').click()
            expect(page.locator('#diagPage')).to_be_visible()
            expect(page.locator('#faultHistory')).to_contain_text('Зупинка вентилятора')
            expect(page.locator('#reset1')).to_be_enabled()
            expect(page.locator('#reset2')).to_be_hidden()
            expect(page.locator('#reset3')).to_have_count(0)
            expect(page.locator('#reset4')).to_be_disabled()
            self.assertEqual(page.evaluate('document.documentElement.scrollWidth'), 360, page.evaluate('''Array.from(document.querySelectorAll('body *')).filter(e=>e.scrollWidth>e.clientWidth+2&&e.clientWidth).map(e=>[e.tagName,e.id,e.className,e.clientWidth,e.scrollWidth])'''))

            with page.expect_event('dialog') as cancel:
                page.once('dialog', lambda dialog: dialog.dismiss())
                page.locator('#reset1').click()
            self.assertIn('FAN 01', cancel.value.message)
            expect(page.locator('#resetStatus')).to_contain_text('Скасовано')
            self.assertFalse(any(path == '/api/fault/reset' for path, *_ in fixture['requests']))

            with page.expect_event('dialog') as accept:
                page.once('dialog', lambda dialog: dialog.accept())
                page.locator('#reset1').click()
            self.assertIn('100%', accept.value.message)
            expect(page.locator('#resetStatus')).to_contain_text('аварію скинуто')
            expect(page.locator('#reset1')).to_be_hidden()
            expect(page.locator('#reset5')).to_be_enabled()
            expect(page.locator('#faultHistory')).to_contain_text('Зупинка вентилятора')
            self.assertIn(('/api/fault/reset', 'channel=1&confirm=1', fixture['origin'], '1'), fixture['requests'])

            with page.expect_event('dialog'):
                page.once('dialog', lambda dialog: dialog.accept())
                page.locator('#reset5').click()
            expect(page.locator('#resetStatus')).to_contain_text('Поточний стан не підтверджує скидання')
            expect(page.locator('#reset5')).to_be_enabled()

            fixture['reject_reset'] = True
            with page.expect_event('dialog'):
                page.once('dialog', lambda dialog: dialog.accept())
                page.locator('#reset5').click()
            expect(page.locator('#resetStatus')).to_contain_text('Аварія вже не зафіксована')
            fixture['online'] = False
            expect(page.locator('#diagSummary')).to_contain_text('Немає актуального зв’язку')
            expect(page.locator('#reset5')).to_be_disabled()
            self.assertEqual([r[1] for r in fixture['requests'] if r[0] == '/api/fault/reset'],
                             ['channel=1&confirm=1', 'channel=5&confirm=1', 'channel=5&confirm=1'])
            self.assertEqual(page_errors, [])
            browser.close()


if __name__ == '__main__':
    unittest.main(verbosity=2)
