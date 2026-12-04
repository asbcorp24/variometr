"""Check that every Russian UI string has an English catalog entry."""
from pathlib import Path
import json
import re
root=Path(__file__).resolve().parents[1]
literal=r'"(?:[^"\\]|\\.)*"'
header=(root/'include/i18n.h').read_text(encoding='utf-8')
entries={json.loads(m.group()) for m in re.finditer(literal,header)}
missing=[]
for path in [*sorted((root/'src').glob('*.cpp')),root/'include/battery.h']:
    for m in re.finditer(literal,path.read_text(encoding='utf-8')):
        value=json.loads(m.group())
        if any('А'<=ch<='я' or ch in 'Ёё' for ch in value) and value not in entries:
            missing.append((str(path.relative_to(root)),value))
assert not missing,repr(missing)
print('PASS: every Russian UI literal has a catalog translation')
