"""Extract production functions for host-only fault injection; no firmware build."""
from pathlib import Path
root = Path(__file__).resolve().parents[1]
s = (root / 'src/main.cpp').read_text(encoding='utf-8')
detect = s[s.index('bool detectQmcP()'):s.index('void printQmcP()')]
compass = s[s.index('void compassTick('):s.index('void printRtc(')]
(root / '.pio').mkdir(exist_ok=True)
(root / '.pio/qmcp_impl.inc').write_text('#include "i18n.h"\n' + detect + compass, encoding='utf-8')
