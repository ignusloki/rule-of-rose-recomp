"""Run with python3 -B recomp/macos/test_profile.py. No game inputs required."""
from pathlib import Path
import tempfile
import unittest

from summarize_profile import hotspots, read_log, summarize


class ProfileTests(unittest.TestCase):
    def load(self, rows, lost=0, cap=1000):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / 'stderr.log'
            header = f'[profile] events {len(rows) + lost}, capacity {cap}\n'
            path.write_text(header + ''.join('[mp] ' + row + '\n' for row in rows))
            return read_log(path)

    def test_device_order_and_window(self):
        rows = [f'field {i} {i*20000000} {i*5000000} {i//2} 0 {i*100}' for i in range(7, 13)]
        rows += [f'drawable {i} {i*20000000} {i} 50 0 0' for i in range(7, 13)]
        rows += [f'pixels 12 0 {i} {value} 640 480' for i, value in [(8, 41), (10, 41), (11, 99)]]
        # Include callbacks outside the measured region, delayed and out of order.
        rows += [f'display 12 0 {i} {ns} 0 0' for i, ns in
                 [(7, 1), (10, 200000000), (8, 160000000), (9, 0), (12, 240000000), (11, 220000000)]]
        rows += ['return 8 160000000 1 0 0 0', 'enqueue 9 181000000 1 1 0 0',
                 'full 11 220000000 5 0 0 0', 'full 12 240000000 5 0 0 0',
                 'gpu 9 180000000 1 8 0 1', 'submit 8 165000000 1 5500 500 1']
        r = summarize(self.load(rows), 8, 12)
        self.assertEqual((r['fields'], r['source_flips'], r['game_thread_cpu_ms']), (4, 2, 5))
        d = r['display']
        self.assertEqual((d['positive'], d['zero'], d['missing']), (3, 1, 0))
        self.assertEqual((d['distinct_hashes'], d['adjacent_repeats']), (2, 1))
        self.assertEqual(d['intervals']['p95_ms'], 40)
        self.assertEqual(d['over25ms'], 1)
        self.assertFalse(d['spans_interval'])
        self.assertIsNone(d['changed_per_s'])
        rows[rows.index('display 12 0 11 220000000 0 0')] = 'display 12 0 11 240000000 0 0'
        complete = summarize(self.load(rows), 8, 12)['display']
        self.assertAlmostEqual(complete['changed_per_s'], 1 / .08)
        self.assertEqual(r['audio']['observed_empty_gaps']['mean_ms'], 21)
        self.assertEqual(r['audio']['full_drops'], 1)
        self.assertIsNone(r['game']['gpu_ms_per_field'])

    def test_unavailable_is_not_zero(self):
        e = self.load(['field 1 1 0 0 0 0', 'field 2 100 0 0 0 0', 'drawable 1 1 1 0 0 0'])
        d = summarize(e, 1, 2)['display']
        self.assertIsNone(d['presentations_per_s'])
        self.assertNotIn('changed_per_s', d)
        with self.assertRaises(ValueError):
            summarize(e, 1, 3)

    def test_interpolation_deadlines(self):
        events = self.load(['field 1 1 0 0 0 0', 'field 2 30000000 28000000 0 0 0',
                            'field 3 40000000 36000000 1 0 1',
                            'package 1 2 11 1 33366666 60000000',
                            'package 2 3 12 0 33366666 50000000',
                            'package 2 4 13 1 33366666 50000000',
                            'sample 2 5 11 1000000 1 40000000',
                            'sample 2 6 12 1000000 0 20000000'])
        row = summarize(events, 1, 3)
        self.assertEqual(row['cpu_pairs_over_ntsc_budget'], 1)
        interp = row['interpolation']
        self.assertEqual(interp['unsampled'], 1)
        self.assertEqual(interp['eligible_sampled'], 1)
        self.assertEqual(interp['first_sample_at_end'], 1)
        self.assertEqual(interp['between_on_rejected'], 0)
        self.assertEqual(interp['at_lead_cap'], 1)

    def test_geometry_per_boundary(self):
        rows = [f'field {i} {i*20000000} {i*5000000} {i//2} 0 0' for i in range(1, 6)]
        self.assertNotIn('geometry', summarize(self.load(rows), 1, 5))
        rows += ['geometry 2 0 1000000 2000000 3000000 4000000',
                 'geometry 4 0 2000000 3000000 4000000 5000000',
                 'geometry 5 0 0 0 0 0']
        self.assertEqual(summarize(self.load(rows), 1, 5)['geometry'],
                         dict(boundaries=2, vu_ms=1.5, pair_ms=2.5, weld_ms=3.5, publish_ms=4.5))

    def test_bad_trace(self):
        with self.assertRaises(ValueError):
            self.load([], lost=1)
        with self.assertRaises(ValueError):
            self.load([], lost=2, cap=1)

    def test_hotspots(self):
        events = self.load(['hot 1 1 1 0 0 0', 'hot 2 2 1 0 0 0', 'hot 2 3 16 0 0 0',
                            'hot 3 4 17 0 0 0', 'hot 3 5 0 0 0 0', 'hot 3 6 0 5 0 0',
                            'hot 4 7 17 0 0 0'])
        symbols = {0: 'f_00000001', 16: 'renderer'}
        result = hotspots(events, 2, 4, symbols)
        self.assertEqual(result['observations'], 4)
        self.assertEqual(result['failures'], 1)
        self.assertEqual(result['generated'], 2)
        self.assertEqual(result['external'], 1)
        self.assertEqual(dict(result['top']), {'f_00000001': 2, 'renderer': 1, 'external': 1})
        with self.assertRaises(ValueError):
            hotspots(events, 5, 6, symbols)


if __name__ == '__main__':
    unittest.main()
