"""Recompile selected TUs with -fstack-usage in /tmp using their build flags.
Measures single C frames, not high-water marks or nested call chains."""
from pathlib import Path
import re,subprocess,shlex,json,tempfile
root=Path(__file__).resolve().parents[1]
report={}
for role in ('home','work'):
    entries=json.loads((root/'workspace'/('plus-build-'+role)/'compile_commands.json').read_text())
    summary={}
    with tempfile.TemporaryDirectory() as temp:
        for entry in entries:
            source=Path(entry['file'])
            if source.name not in ['display.c','keyview.c','hog.c','usb_hid.c','input_listener.c','keymap.c','event_manager.c','zmk_keymap.c','plus.c','game_hold.c','input.c','input_split.c','output.c']:continue
            if not str(source).startswith('/work/'):continue
            args=shlex.split(entry['command'])
            target=Path(temp)/('stack-'+str(len(summary)))
            args[args.index('-o')+1]=str(target)+'.o'
            args.append('-fstack-usage')
            subprocess.run(args,check=True,cwd=entry['directory'])
            frames=[]
            for line in target.with_suffix('.su').read_text().splitlines():
                path,n,kind=line.split('\t')
                frames.append(dict(function=path.split(':')[-1],bytes=int(n),kind=kind))
            if frames:
                frames.sort(key=lambda f:-f['bytes'])
                summary[source.name]=frames
                print(role,source.name,frames[0],flush=True)
        assert {'display.c','keyview.c','usb_hid.c','hog.c'}<=summary.keys()
    report[role]=summary
(root/'verification'/'stack-frames.json').write_text(json.dumps(dict(method=__doc__,hardware_tested=False,roles=report),indent=2)+'\n')
