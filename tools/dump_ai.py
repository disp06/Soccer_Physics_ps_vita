"""Show the v1.02 or Christmas learner profile without modifying it."""
from pathlib import Path
import sys
raw = Path(sys.argv[1] if len(sys.argv)>1 else 'SOCP00001-ai.bin').read_bytes()
if len(raw)==10 and raw[:5]==b'SPAI\x02':
    version, rounds, choice, *values = raw[4:]
elif len(raw)==6 and raw[0]==1:
    version, rounds, choice, *values = raw
else:
    raise SystemExit('Unknown or truncated learner file')
if choice>=3:
    raise SystemExit('Invalid policy index')
print(f'format={version} goals_mod_256={rounds} choice={choice} values={values}')
print('striker steps:', ([7,4,10] if version==1 else [4,2,6])[choice])
