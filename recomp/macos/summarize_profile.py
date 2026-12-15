#!/usr/bin/env python3
"""Summarize a half-open range of Mac player fields using a --profile stderr log."""
import argparse
from collections import defaultdict, namedtuple
import json
import math
from pathlib import Path
import re
from statistics import mean

Event = namedtuple('Event', 'field ns a b c d')


def distribution(times_ns):
    """Nearest-rank percentiles. Missing instrumentation is not a zero duration."""
    t = sorted(v / 1e6 for v in times_ns)
    if not t:
        return None
    return dict(n=len(t), mean_ms=mean(t), max_ms=t[-1],
                **{'p%d_ms' % p: t[math.ceil(p * len(t) / 100) - 1] for p in (50, 95, 99)})


def read_log(path):
    events = defaultdict(list)
    size = None
    for line in path.read_text(errors='replace').splitlines():
        if line.startswith('[profile] events '):
            size, cap = map(int, re.findall(r'\d+', line))
            if size > cap:
                raise ValueError('Trace overflow. Shorten the capture.')
        if line.startswith('[mp] '):
            _, key, *values = line.split()
            events[key].append(Event(*map(int, values)))
    if not size or sum(map(len, events.values())) != size:
        raise ValueError('Missing or incomplete profile. Exit the player normally.')
    return events


def summarize(events, start, end):
    fields = {e.field: e for e in events['field']}
    if start not in fields or end not in fields or end <= start or any(i not in fields for i in range(start, end + 1)):
        raise ValueError('Choose an increasing interval with both endpoints recorded.')
    lo, hi = fields[start], fields[end]
    n = end - start
    seconds = (hi.ns - lo.ns) / 1e9

    def rows(name):
        return [r for r in events[name] if start <= r.field < end]

    def total(name, column, role=None):
        return sum(getattr(r, column) for r in rows(name)
                   if role is None or r.a == role) / n / 1e6

    field_deltas = [fields[i + 1].ns - fields[i].ns for i in range(start, end)]
    result = dict(start=start, end=end, fields=n, seconds=seconds, fields_per_s=n / seconds,
                  source_flips=hi.b - lo.b, gs_skipped=hi.c - lo.c, primitives=hi.d - lo.d,
                  field_wall=distribution(field_deltas), game_thread_cpu_ms=(hi.a - lo.a) / n / 1e6,
                  video_wall_ms=total('work', 'b'), pairing_wall_ms=total('work', 'c'),
                  sleep_ms=total('pace', 'b'), schedule_resets=sum(r.d for r in rows('pace')),
                  cut_or_low_match=[r.field for r in rows('work') if r.d])
    # Game work spans two fields. Never infer missed game frames from long single fields.
    pairs = range(start, end - 1, 2)
    result['two_fields'] = distribution([fields[i + 2].ns - fields[i].ns for i in pairs])
    pair_cpu = [fields[i + 2].a - fields[i].a for i in pairs]
    result['two_fields_cpu'] = distribution(pair_cpu)
    result['cpu_pairs_over_ntsc_budget'] = sum(t > 33366666 for t in pair_cpu)
    result['video_cpu_ms'] = sum(r.a - fields[r.field].a for r in rows('work')) / n / 1e6
    result['cpu_outside_video_ms'] = result['game_thread_cpu_ms'] - result['video_cpu_ms']
    result['outside_video_wall_ms'] = seconds * 1000 / n - result['video_wall_ms'] - result['sleep_ms']
    geometry = rows('geometry')
    if geometry:
        result['geometry'] = dict(boundaries=len(geometry), **{
            name: mean(getattr(r, column) for r in geometry) / 1e6
            for name, column in zip(('vu_ms', 'pair_ms', 'weld_ms', 'publish_ms'), 'abcd')
        })

    # Associate via drawable ordinal, not callback order. Include callbacks received
    # after the interval for surfaces obtained inside it.
    acquired = rows('drawable')
    displayed = {r.a: r.b for r in events['display']}
    pixels = {r.a: r.b for r in events['pixels']}
    times = sorted((displayed[r.a], r.a) for r in acquired if displayed.get(r.a))
    intervals = [y[0] - x[0] for x, y in zip(times, times[1:])]
    span = sum(intervals) / 1e9
    # A covered window can still return many drawables with zero timestamps.
    # Don't extrapolate a fast visible prefix to the rest of the walk.
    covered = span > 0 and span >= 0.95 * seconds
    display = result['display'] = dict(acquired=len(acquired), positive=len(times),
                                       timestamp_span_s=span, spans_interval=covered,
                                       zero=sum(displayed.get(r.a) == 0 for r in acquired),
                                       missing=sum(r.a not in displayed for r in acquired),
                                       intervals=distribution(intervals), over25ms=sum(t > 25000000 for t in intervals),
                                       presentations_per_s=len(intervals) / span if covered else None,
                                       drawable_wait_ms=total('drawable', 'b'))
    # Only use one-to-one acquisition order on a single, stable swapchain.
    presents = events['present']
    if presents:
        ids = [r.c for r in presents]
        draw_ids = [r.a for r in events['drawable']]
        if (not draw_ids or ids != list(range(ids[0], ids[-1] + 1)) or
                draw_ids != list(range(draw_ids[0], draw_ids[-1] + 1)) or
                abs(ids[-1] - draw_ids[-1]) > 1 or abs(ids[0] - draw_ids[0]) > 1):
            raise ValueError('Swapchain and drawable sequences disagree')
    if times and all(i in pixels for _, i in times):
        crc = [pixels[i] for _, i in times]
        changed = sum(a != b for a, b in zip(crc, crc[1:]))
        display.update(distinct_hashes=len(set(crc)), adjacent_repeats=len(crc) - 1 - changed,
                       changed_per_s=changed / span if covered else None)
    if rows('blit'):
        result['software_blit'] = distribution([e.b for e in rows('blit')])
    for role, name in [(1, 'game'), (0, 'presenter')]:
        gpu = [r.c for r in events['gpu'] if r.a == role and start <= r.b < end]
        submits = [r for r in rows('submit') if r.a == role]
        if not submits and not gpu:
            continue
        result[name] = dict(submits=len(submits), submit_ms=total('submit', 'b', role),
                            lock_ms=total('submit', 'c', role), fence_ms=total('fence', 'b', role),
                            acquire_ms=total('acquire', 'b', role), present_ms=total('present', 'b', role),
                            invalid_timers=gpu.count(0), gpu_submission=distribution([v for v in gpu if v]),
                            gpu_ms_per_field=sum(gpu) / n / 1e6 if gpu and all(gpu) else None)
    if rows('sample'):
        samples, packages = rows('sample'), rows('package')
        first = {}
        for sample in events['sample']:
            first.setdefault(sample.a, sample)
        used = [first[e.a] for e in packages if e.b and e.a in first]
        result['interpolation'] = dict(
            published=len(packages), unsampled=sum(e.a not in first for e in packages),
            eligible_sampled=len(used), first_sample_at_end=sum(e.b == 1000000 for e in used),
            at_lead_cap=sum(e.d == 60000000 for e in packages),
            in_between=sum(0 < e.b < 1000000 for e in samples), at_start=sum(e.b == 0 for e in samples),
            at_end=sum(e.b == 1000000 for e in samples), eligible=sum(e.b for e in packages),
            between_on_rejected=sum(0 < e.b < 1000000 and not e.c for e in samples),
            rejected_fields=[e.field for e in packages if not e.b],
            duration=distribution([e.c for e in packages]), replay_wall=distribution([e.b for e in rows('replay')]),
            present_wall=distribution([e.c for e in rows('replay')]), thread_cpu=distribution([e.d for e in rows('replay')]))
    # Buffer returns describe AudioQueue occupancy, not the sound at the speakers.
    returned = rows('return')
    enqueued = rows('enqueue')
    if returned or enqueued:
        occupancy = sorted(returned + enqueued, key=lambda e: e.ns)
        empty = [b.ns - a.ns for a, b in zip(occupancy, occupancy[1:]) if not a.b]
        result['audio'] = dict(enqueued=len(enqueued), returned=len(returned),
                               empty_returns=sum(e.b == 0 for e in returned), full_drops=len(rows('full')),
                               observed_empty_gaps=distribution(empty),
                               queue_min=min((e.b for e in returned), default=None),
                               queue_max=max((e.b for e in enqueued), default=None),
                               stretched_fields=sum(r.b for r in rows('mix')),
                               enqueue_gaps=distribution([b.ns - a.ns for a, b in zip(enqueued, enqueued[1:])]))
    return result


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('log', type=Path)
    cli.add_argument('first', type=int)
    cli.add_argument('end', type=int)
    args = cli.parse_args()
    print(json.dumps(summarize(read_log(args.log), args.first, args.end), indent=2))
