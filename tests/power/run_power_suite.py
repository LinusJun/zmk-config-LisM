"""Focused power-policy regression; deliberately not the historical full suite."""
from pathlib import Path
import hashlib,json,subprocess,sys
r=Path(__file__).resolve().parents[2]
v=r/'verification'
groups=[(n,[[sys.executable,str(r/'tests/power'/f)]]) for n,f in (
    ('right-radio-coordination','right_power_state.py'),
    ('right-peer-backoff','right_peer_backoff.py'),
    ('standalone-status','standalone_status.py'),
    ('left-held-mode-switch','mode_wait.py'))]
groups.append(('two-receiver-bank-and-mode-chord',[
    ['gcc','-std=c11','-Wall','-Wextra','-fsanitize=address,undefined',str(r/'tests/power/core.c'),
     str(r/'source/src/ble_route/receivers.c'),str(r/'source/src/ble_route/chord.c'),'-o',str(v/'core_test')],
    [str(v/'core_test')]]))
results=[]
for name,commands in groups:
    log=v/(name+'.log');rc=0
    with log.open('w') as f:
        for cmd in commands:
            rc=subprocess.run(cmd,cwd=r,stdout=f,stderr=subprocess.STDOUT).returncode
            if rc:break
    results.append({'name':name,'passed':rc==0,'log':log.name})
    print(('PASS ' if not rc else 'FAIL ')+name,flush=True)
    if rc:print(log.read_text()[-7000:]);break
record={'passed':len(results)==len(groups) and all(x['passed'] for x in results),
        'source_sha256':json.loads((r/'artifacts/right-build.json').read_text())['source_sha256'],
        'groups':results,
        'test_file_sha256':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted((r/'tests/power').iterdir()) if p.is_file()},
        'hardware_tested':False,
        'limitations':['Production policy functions are exercised with kernel, radio and GATT test doubles.',
                       'No physical current, RF endurance, input latency or pair migration measured.',
                       'Not the historical full 18-group/seven-target regression.']}
(v/'power-suite.json').write_text(json.dumps(record,indent=2)+'\n')
sys.exit(0 if record['passed'] else 1)
