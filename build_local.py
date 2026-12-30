from pathlib import Path
import os,sys,subprocess,shutil,json,hashlib
BASE=Path(__file__).resolve().parent;ROOT=BASE/'source';deps=Path('/deps');ws=BASE/'workspace';ws.mkdir(exist_ok=True)
os.environ.update(GIT_CONFIG_COUNT='1',GIT_CONFIG_KEY_0='safe.directory',GIT_CONFIG_VALUE_0='*',ZEPHYR_TOOLCHAIN_VARIANT='zephyr',ZEPHYR_SDK_INSTALL_DIR='/opt/zephyr-sdk-0.16.9',ZEPHYR_BASE='/deps/zephyr')
sys.path.insert(0,str(ROOT/'tools'))
from prepare_display import prepare as display_prepare
from verify_uf2_partition import verify as verify_uf2
from prepare_studio_messages import prepare as messages_prepare
def source_fingerprint():
 h=hashlib.sha256()
 for path in sorted(ROOT.rglob('*')):
  if path.is_file() and '__pycache__' not in path.parts and '.git' not in path.parts:
   h.update(path.relative_to(ROOT).as_posix().encode()+b'\0'+path.read_bytes())
 h.update(Path(__file__).read_bytes())
 return h.hexdigest()
source_sha=source_fingerprint()
PINS={'modules/msgs/zmk-studio-messages':'6cb4c283e76209d59c45fbcb218800cd19e9339d','zmk':'9ebbeff0a8b69a42f14aec022cdf16c7a107b9e0','zephyr':'10ba6d0cb38bc3d258775d27982f707599320085','prospector-zmk-module':'ed98221f3b52b7066dbb10ba3af8a29150b93a5a','zmk-driver-paw3222':'df652881be2520bde4f64ab6ca35e4c5708f4f9b','zmk-rgbled-widget':'e6b467792a1dabef8cfa5c9fd26bfefc9c16662b','zmk-feature-charge-indicator':'f0d311ed7804cda0e5837ef902f0419aeace4a88'}
for name,sha in PINS.items():
 assert subprocess.check_output(['git','-C',str(deps/name),'rev-parse','HEAD'],text=True).strip()==sha,name
 assert not subprocess.check_output(['git','-C',str(deps/name),'status','--porcelain','-uno'],text=True),name+' is modified'
mods=subprocess.check_output(['west','list','-f','{abspath}'],cwd=deps,text=True).splitlines()
message_module=next(Path(x) for x in mods if Path(x).name=='zmk-studio-messages')
messages_prepare(message_module,ws/'studio-messages')
mods=[x for x in mods if Path(x).is_dir() and Path(x).name not in ['config','prospector-zmk-module','zmk-feature-split-esb','zmk-studio-messages']]+[str(ws/'studio-messages')]
from prepare_plus import drivers
local_drivers=['zmk-driver-paw3222','zmk-rgbled-widget']
for name in local_drivers:
 if (ws/name).exists():shutil.rmtree(ws/name)
 shutil.copytree(deps/name,ws/name,ignore=shutil.ignore_patterns('.git'))
drivers(ws,ROOT)
mods=[str(ws/Path(x).name) if Path(x).name in local_drivers else x for x in mods]
for target in sys.argv[1:]:
 central=target in ['home','work','right'];dongle=target in ['home','work'];reset=target=='reset'
 display=ws/('display-'+target)
 if dongle:
  if display.exists():shutil.rmtree(display)
  shutil.copytree(deps/'prospector-zmk-module',display,ignore=shutil.ignore_patterns('.git'))
  display_prepare(display,ROOT)
 selected=mods+[str(ROOT)]+([str(ROOT/'vendor'/n) for n in ('zmk-layout-shift','zmk-feature-os-detection','zmk-feature-watchdog','zmk-feature-input-stream')] if central else [])+([str(display)] if dongle else [])
 shield={'left':'lism_left rgbled_adapter','right':'lism_right rgbled_adapter','home':'lism_dongle prospector_adapter','work':'lism_dongle prospector_adapter','joystick':'lism_joystick','circlepad':'lism_circlepad','reset':'settings_reset'}[target]
 build=ws/('plus-build-'+target)
 opts=[]
 if not reset:
  opts=['-DEXTRA_CONF_FILE='+str(ROOT/'config/ble-common.conf')+';'+str(ROOT/f'config/ble-{target}.conf')+(';' + str(ROOT/'config/studio.conf') if central else '')]
  release=int((ROOT/'studio_release.txt').read_text().strip())
  assert 9<=release<=255
  opts+=['-DLISM_WEB_RELEASE='+str(release),'-DLISM_WEB_BUILD='+source_sha[:16],'-DCONFIG_UART_LINE_CTRL=y']
  if not dongle:opts+=['-DCONFIG_UART_CONSOLE=n']
  if dongle:opts+=['-DCONFIG_ZMK_OS_DETECTION_USB=y']
  if target=='right':
   overlay=ws/'right.overlay';overlay.write_text('#include "'+str(ROOT/'boards/shields/lism/lism_dongle.overlay')+'"\n/ { chosen { zmk,kscan = &kscan0; }; };\n')
   opts+=['-DDTC_OVERLAY_FILE='+str(overlay)]
  if dongle:opts+=['-DSNIPPET=zmk-usb-logging;studio-rpc-usb-uart','-DCONFIG_LOG_PROCESS_THREAD_STARTUP_DELAY_MS=0','-DCONFIG_LOG_BUFFER_SIZE=2048']
 if target in ['home','work','right','left','reset']:
  opts += ['-DEXTRA_DTC_OVERLAY_FILE='+str(ROOT/'boards/shields/lism/lism_studio_storage.overlay')+(';' + str(ROOT/'boards/shields/lism/lism_studio.overlay') if central else '')+(';' +str(ROOT/'boards/shields/lism/lism_led.overlay') if target in ['left','right'] else ''), '-DCONFIG_LISM_STUDIO_STORAGE=y', '-DCONFIG_SETTINGS_NVS_SECTOR_COUNT=8', '-DCONFIG_SOC_FLASH_NRF_PARTIAL_ERASE=y']
 if target in ['joystick','circlepad']:
  opts+=['-DEXTRA_DTC_OVERLAY_FILE='+str(ROOT/'boards/shields/lism/lism_studio_storage.overlay')]
 if target in ['left','right']:opts+=['-DCONFIG_PWM=y']
 cmd=['cmake','-S',str(deps/'zmk/app'),'-B',str(build),'-G','Ninja','-DBOARD=xiao_ble//zmk','-DZephyr_DIR=/deps/zephyr/share/zephyr-package/cmake','-DZMK_CONFIG='+str(ROOT/'config'),'-DZMK_EXTRA_MODULES='+str(ROOT),'-DZEPHYR_MODULES='+';'.join(selected),'-DSHIELD='+shield,*opts]
 stages=[('configure',cmd)]
 stages.append(('build',['cmake','--build',str(build),'-j8']))
 for stage,command in stages:
  log=ws/f'{target}-{stage}.log';print(target,stage,flush=True)
  with log.open('w') as f:rc=subprocess.run(command,stdout=f,stderr=subprocess.STDOUT).returncode
  if rc:print(log.read_text()[-19000:]);sys.exit(rc)
 conf=(build/'zephyr/.config').read_text();c=dict(line.split('=',1) for line in conf.splitlines() if line.startswith('CONFIG_'))
 if not reset:
  assert c.get('CONFIG_ZMK_SPLIT_BLE')=='y'
  assert c.get('CONFIG_UART_LINE_CTRL')=='y' and c.get('CONFIG_USB_CDC_ACM')=='y'
  if dongle: assert int(c['CONFIG_USB_MAX_NUM_TRANSFERS'])>=6
  if not dongle: assert c.get('CONFIG_UART_CONSOLE')!='y' and c.get('CONFIG_ZMK_USB')!='y'
  assert c.get('CONFIG_ZMK_SPLIT_ESB')!='y'
  assert c.get('CONFIG_BT_LL_SOFTDEVICE')!='y'
  assert c.get('CONFIG_BT_KEYS_OVERWRITE_OLDEST')!='y'
  assert c.get('CONFIG_ZMK_SETTINGS_RESET_ON_START')!='y'
 out=BASE/'artifacts';out.mkdir(exist_ok=True)
 name={'home':'LisM_BLE_Prospector169_HOME_Joysticks.uf2','work':'LisM_BLE_Prospector169_WORK_KeyboardOnly.uf2','left':'LisM_BLE_Left_4waystick.uf2','right':'LisM_BLE_Right_Trackball_Standalone.uf2','joystick':'LisM_BLE_JP19.uf2','circlepad':'LisM_BLE_CirclePad.uf2','reset':'OPTIONAL_settings_reset_XIAO_nRF52840.uf2'}[target]
 data=(build/'zephyr/zmk.uf2').read_bytes();assert len(data)%512==0
 if target in ['home','work','right','left','reset']:
  assert int(c['CONFIG_FLASH_LOAD_OFFSET'],0)==0x27000
  assert int(c['CONFIG_FLASH_LOAD_SIZE'],0)==0xbd000
  assert c.get('CONFIG_SETTINGS_NVS_SECTOR_COUNT')=='8'
  assert c.get('CONFIG_NVS_DATA_CRC')!='y'
  assert c.get('CONFIG_NVS_INIT_BAD_MEMORY_REGION')!='y'
  uf2_bounds=verify_uf2(build/'zephyr/zmk.uf2')
 else: uf2_bounds=verify_uf2(build/'zephyr/zmk.uf2')
 (out/name).write_bytes(data);(out/(target+'.config')).write_text(conf)
 (out/(target+'.dts')).write_bytes((build/'zephyr/zephyr.dts').read_bytes())
 assert source_fingerprint()==source_sha,'Sources changed during build; rebuild all deliverables'
 rec={'target':target,'file':name,'sha256':hashlib.sha256(data).hexdigest(),'size':len(data),'source_sha256':source_sha,'pins':PINS,'hardware_tested':False,'uf2_bounds':uf2_bounds}
 (out/(target+'-build.json')).write_text(json.dumps(rec,indent=2)+'\n');print('SUCCESS',name,flush=True)
