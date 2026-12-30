"""Generate the test translation unit from the real OPERATOR widgets."""
from pathlib import Path
import subprocess,sys
subprocess.run([sys.executable,"-B","tests/lvgl/fullscreen.py"],check=True)
p=Path('verification/replay.c')
s=p.read_text()
s=s[:s.index('static FILE *trace;')]+s[s.index('int main(int argc'):]
s=s[:s.index('    snprintf(path,sizeof(path),"verification/%s-%s.frames"')]
s=s.replace('    const char *role=argc','    assert(argc==5);int rows=atoi(argv[2]);assert(rows==36||rows==48);\n    const char *role=argc')
s=s.replace('verification/fixtures/%s-model.bin','verification/r29/%s-model.bin')
s=s.replace('lv_init();lv_display','assert(!lism_model_validate(&model,!strcmp(role,"home")?1:2));\n    lv_init();lv_display')
s=s.replace('d,buf,NULL,sizeof(buf),','d,buf,NULL,rows*280*2,')
s=s.replace('lism_vivid=(argc<3);','lism_vivid=atoi(argv[3]);').replace('prefs=KV_ENABLED|KV_LARGE_BALL;', 'prefs=KV_ENABLED|(atoi(argv[4])?KV_LARGE_BALL:0);')
s=s.replace('int main(int argc',Path('tests/lvgl/r29-check.inc').read_text()+'\nint main(int argc')
s+=Path('tests/lvgl/r29-body.inc').read_text()
p.with_name('r29.c').write_text(s)
