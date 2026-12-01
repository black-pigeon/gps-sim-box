from pathlib import Path
from runpy import run_path
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / 'tools/e316/observe-web-run.py'
NS = 10**9
RUN = '0123456789abcdef'
OTHER = 'abcdef0123456789'


def poll(s, state, armed, drained, run_id=RUN, delay=80_000_000):
    sent = round(s * NS)
    return dict(send_ns=sent, receive_ns=sent + delay, status=dict(
        run_id=run_id, state=state, armed=armed, drained=drained,
        cleanup='confirmed' if state == 'done' else 'pending'))


class CaptureWindow(unittest.TestCase):
    def setUp(self):
        self.extract = run_path(str(SCRIPT))['extract_window']
        self.accepted = dict(run_id=RUN, state='accepted')
        self.polls = [poll(5, 'done', True, True, OTHER), poll(11.9, 'accepted', False, False),
                      poll(12.15, 'running', True, False), poll(111.8, 'running', True, False),
                      poll(112.05, 'draining', True, True), poll(112.3, 'done', True, True)]

    def test_conservative_bounds_and_exact_terminal_receipt(self):
        window, final = self.extract(self.polls, self.accepted)
        self.assertEqual(window, dict(run_id=RUN, runner_status=0, start_min_ns=11_900_000_000,
                                      start_max_ns=12_230_000_000, end_min_ns=111_800_000_000,
                                      end_max_ns=112_130_000_000))
        self.assertEqual(final, self.polls[-1]['status'])

    def test_does_not_infer_from_acceptance_when_poll_misses_arm(self):
        self.polls.pop(1)
        with self.assertRaisesRegex(ValueError, 'ARM'):
            self.extract(self.polls, self.accepted)

    def test_does_not_count_terminal_failure_or_stop_as_completion(self):
        for state in ('stopped', 'failed', 'cleanup_unconfirmed', 'draining'):
            with self.subTest(state=state):
                self.polls[-1]['status']['state'] = state
                with self.assertRaisesRegex(ValueError, 'completion'):
                    self.extract(self.polls, self.accepted)

    def test_refuses_a_wide_bound(self):
        self.polls[1]['send_ns'] -= NS
        self.polls[1]['receive_ns'] -= NS
        with self.assertRaisesRegex(ValueError, 'uncertain'):
            self.extract(self.polls, self.accepted)

    def test_refuses_nonmonotonic_poll_trace_and_run_replacement(self):
        with self.assertRaisesRegex(ValueError, 'timing'):
            self.extract(self.polls[:3] + [self.polls[1]] + self.polls[3:], self.accepted)
        with self.assertRaisesRegex(ValueError, 'changed'):
            self.extract(self.polls[:3] + [poll(13, 'idle', False, False, '')] + self.polls[3:], self.accepted)

    def test_refuses_flag_regression_with_same_run(self):
        self.polls[3]['status']['armed'] = False
        with self.assertRaisesRegex(ValueError, 'regress'):
            self.extract(self.polls, self.accepted)

    def test_a_network_error_does_not_fabricate_a_boundary(self):
        error = dict(send_ns=12 * NS, receive_ns=12 * NS + 80_000_000, error='timeout')
        window, _ = self.extract(self.polls[:2] + [error] + self.polls[2:], self.accepted)
        self.assertEqual(window['start_min_ns'], self.polls[1]['send_ns'])
