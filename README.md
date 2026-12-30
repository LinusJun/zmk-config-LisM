# LisM Studio R26 · 2026-12-30

本分支以 BLE 版 R25 和安卓 R25.1 为基础，配套固件标识为 `feafcf8c6680abf3`。普通 LisM 两半可以随同一套键盘在两只 1.69 英寸 Prospector 间切换，保持独立右手模式。Home 另有 JP19 与 CirclePad 开机 15 秒搜索，Work 不连接外置摇杆。不要混刷角色。

[47 项上游对照及限制](UPSTREAM.md) · [固件源码](https://github.com/LinusJun/zmk-config-LisM/tree/codex/lism-studio-r26) · [网页与安卓源码](https://github.com/LinusJun/keeb-studio/tree/codex/lism-studio-r26)

## 更新前

请分别备份 Home、Work 及独立右手。配对仍在原设备的 NVS，备份不含密钥。六份常规应用保留设置区和蓝牙身份。不要刷 settings_reset。R26 兼容旧配置读取，保存新版快照后旧固件无法完整读取新格式，请留好升级前的备份。更新时保持供电，看到重启并核对版本后再拔线。没有双应用自动回滚。

保留八层、42 个本体位置、16 个模块位置、23 组默认组合键、Game 的 F/Z 续按、Device Snap、独立 X/Y 补偿和接收器屏幕样式。R26 增加连接诊断、每主机布局、自动选层、分层滚轮、64 步宏等，修复清空动作后的旧引用和加载、保存、断线恢复问题。新映射与输入流不会在更新时自动开启。

编译与软件验证已完成。无线、输入流互操作、耗电和升级保留配对还需用实际设备验证。
 
## 固件构建

在本仓库根目录执行。依赖为 Git、Python 3、west 和 Docker。`source/config/west.yml` 与 `build_local.py` 锁定版本，`source/vendor` 含适配后的上游模块。请按 LF 和文件原名检出，源码目录有额外文件会改变构建标识。首次准备依赖需要联网。

```sh
mkdir -p deps
cp -R source/config deps/config
(cd deps && west init -l config && west update)
docker run --rm --platform linux/amd64 --network none \
  -e PYTHONDONTWRITEBYTECODE=1 -e CCACHE_DIR=/work/workspace/.ccache \
  -v "$PWD/deps:/deps:ro" -v "$PWD:/work" -w /work \
  zmkfirmware/zmk-build-arm:4.1-branch \
  python3 build_local.py home work right left joystick circlepad
```

镜像在 `artifacts/`。每个角色同时生成构建信息、DTS 和最终配置。`source/` 是生成器输入，板级旧文档用于追溯，以本文件为构建入口。`build_local.py` 在 `workspace/` 的私有副本内适配屏幕、ZMK 和驱动，不修改依赖仓库。

### 开发验证

完整检查另建清除镜像以验证边界。下面只编译和运行模拟，不涉及实际刷写。请勿把该清除镜像放进安装包。实际签名更新包可从配套发行包的 `signed-update/ota` 只读挂载到 `/ota`。没有该目录时可略过最后一行测试。

```sh
docker run --rm --platform linux/amd64 --network none \
  -e PYTHONDONTWRITEBYTECODE=1 -v "$PWD/deps:/deps:ro" -v "$PWD:/work" \
  -v "$PWD/../signed-update/ota:/ota:ro" -w /work \
  zmkfirmware/zmk-build-arm:4.1-branch bash -ec '
    python3 build_local.py reset
    python3 tests/verify_candidate.py
    bash tests/run_r25.sh core
    python3 tests/transaction_test.py
    bash tests/run_r25.sh delivery'
```

`tests/run_r25.sh` 沿用历史文件名，已覆盖 R26。`verification/keymap-and-provenance.json` 记录发行时的镜像摘要及三主控键位对照。`tests/inspect_r*.py` 属于旧版本的复盘脚本，可能引用外部历史包。构建标识是 `source/` 和 `build_local.py` 的 SHA-256 前 16 位。各二进制的文件摘要另行核验。

### 维护

`source/src/studio` 管理版本迁移、设置、射频及事务，`source/src/ota` 管理分片校验与安装。保留专用 Studio 快照区 `0xe4000` 和原 NVS `0xec000`，各 32 KiB。Home 静态链接余量约 15.3 KiB，运行峰值另计，保留分配失败处理和升级互斥。发布时只打包六个正常角色。私钥不可入库。

许可证及上游声明见 `source/LICENSE`、`source/TRACKBALL-NOTICES.txt` 和各模块目录。
