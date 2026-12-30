"""Verify all delivered owners against R25 keys/combos and the build provenance."""
from pathlib import Path
import json,hashlib,importlib.util
root=Path(__file__).resolve().parents[1];project=root.parent;v=root/'verification'
spec=importlib.util.spec_from_file_location('inventory',root/'tests/inventory.py')
mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
baseline=json.loads((v/'fixtures/r25-baseline.json').read_text())
assert len(baseline['layers'])==8
assert sum(len(row['bindings']) for row in baseline['layers'])==464
assert len(baseline['combos'])==23
checks={role:json.loads(json.dumps(mod.read_dts(root/f'artifacts/{role}.dts')))==baseline for role in ['home','work','right']}
assert all(checks.values()),checks
def fingerprint(path):
 h=hashlib.sha256()
 for p in sorted((path/'source').rglob('*')):
  if p.is_file() and '__pycache__' not in p.parts and '.git' not in p.parts:h.update(p.relative_to(path/'source').as_posix().encode()+b'\0'+p.read_bytes())
 h.update((path/'build_local.py').read_bytes());return h.hexdigest()
source=fingerprint(root);images=[]
for role in ['home','work','right','left','reset','joystick','circlepad']:
 record=json.loads((root/f'artifacts/{role}-build.json').read_text());assert record['source_sha256']==source,role
 data=(root/'artifacts'/record['file']).read_bytes();assert hashlib.sha256(data).hexdigest()==record['sha256'],role
 images.append(record)
record={'passed':True,'source_sha256':source,'home_work_right_equal_r25':checks,
 'layers':8,'logical_positions':58,'bindings':464,'combos':23,'game_combos_50ms':5,
 'images':images,'hardware_tested':False}
(v/'keymap-and-provenance.json').write_text(json.dumps(record,indent=2)+'\n');print('PASS 7 UF2 hashes, pinned source, 464 unchanged bindings, 23 unchanged combos')
