"""Offline regression gate for decoded pulse rows. Does not qualify media."""
import runpy
from pathlib import Path

compare_phase = runpy.run_path(str(Path(__file__).with_name('macos-analyze-av-sync.py')))['compare_phase']


def compare(source, receiver):
    def media(rows):
        return {'mediaPassed': True, 'pairs': [{'id': i, 'offsetMs': t} for i, t in rows]}
    return compare_phase('pairing', media(source), media(receiver), 60, 50)


marks = [(i, 0) for i in range(28)]
assert compare(marks, marks)['passed']
assert compare(marks, marks[:26])['passed']
assert not compare(marks, marks[:25])['passed']
assert not compare(marks, marks[:25] + marks[22:25])['passed']
assert not compare(marks, [marks[0]] * 28)['passed']
assert not compare(marks, marks[:-1] + [(27, 51)])['passed']

for duplicate in (0, 125):
    repeated = marks[:-1] + [(26, duplicate)]
    for side in ('source', 'receiver'):
        result = compare(repeated, marks) if side == 'source' else compare(marks, repeated)
        assert not result['passed']
        assert result['ambiguous' + side.title() + 'PulseIds'] == [26]
        assert len(result[side]['pairs']) == 28
        assert len(result['pairs']) == 26
        assert result['medianAdditionalOffsetMs'] == 0
        assert all(p['pulseId'] != 26 for p in result['pairs'])
print('A/V pulse pairing checks passed')
