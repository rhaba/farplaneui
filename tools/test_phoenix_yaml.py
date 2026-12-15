"""
Checks tools/phoenix_yaml.py: the RFC 7386 merge and the module data folders, as Phoenix's map server applies them.
No Phoenix checkout needed.

    python tools/test_phoenix_yaml.py      (ctest runs it as phoenix_yaml)

Exit 0: every check passed. Exit 1: each failure is printed with what was expected. Exit 77: PyYAML is missing.
"""
import os
import sys

try:
    import yaml  # noqa: F401  (phoenix_yaml needs it)
except ImportError:
    print('SKIP: PyYAML is not installed (pip install pyyaml)')
    sys.exit(77)  # ctest: SKIP_RETURN_CODE

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import phoenix_yaml  # noqa: E402

failures = 0


def check(got, want, what):
    global failures
    if got != want:
        failures += 1
        print(f'FAIL: {what}: expected {want!r}, got {got!r}')


merge = phoenix_yaml.merge
check(merge({'a': 1, 'b': 2}, {'b': 3}), {'a': 1, 'b': 3}, 'a patch value replaces the base value')
check(merge({'a': 1, 'b': 2}, {'b': None}), {'a': 1}, 'null deletes a key')
check(merge({'a': {'x': 1, 'y': 2}}, {'a': {'y': None, 'z': 3}}), {'a': {'x': 1, 'z': 3}}, 'maps merge, nested null deletes')
check(merge({'a': [1, 2, 3]}, {'a': [4]}), {'a': [4]}, 'a list replaces whole')
check(merge({'a': 1}, {'a': {'b': 2}}), {'a': {'b': 2}}, 'a map over a scalar replaces it')
check(merge({'a': {'b': 2}}, 5), 5, 'a non-map patch replaces the document')
check(merge({}, {'a': {'b': None, 'c': 1}}), {'a': {'c': 1}}, 'nulls under a new key are dropped')
base = {'a': {'b': 1}}
merge(base, {'a': {'b': 2}})
check(base, {'a': {'b': 1}}, 'the base is left unchanged')

roots = phoenix_yaml.data_roots
check(roots(['era/data', 'phoenix/data', 'era/data/wotg']), ['era/data', 'phoenix/data', 'era/data/wotg'],
      'an entry with a data component is its own folder, in init.txt order')
check(roots(['phoenix/sql', 'phoenix/cpp', 'phoenix/dynamis/lua/']), ['phoenix/data'],
      'other entries stand for their module\'s data folder, used once')
check(roots(['era/data', 'era/sql/rov']), ['era/data'], 'a folder already listed keeps its first place')
check(roots(['custom/lua/claim_shield.lua']), ['custom/data'], 'a file entry stands for its module\'s data folder')

if failures:
    print(f'{failures} check(s) failed')
    sys.exit(1)
print('phoenix_yaml: all checks passed')
