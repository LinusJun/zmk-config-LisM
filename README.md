# LisM Studio R28 · 2026-12-30

基于 [R27](https://github.com/LinusJun/zmk-config-LisM/tree/codex/lism-studio-r27-ram)，构建号为 `42707b29a49e078b`。[配套客户端](https://github.com/LinusJun/keeb-studio/tree/codex/lism-studio-r28-usb) 内置同一批签名固件。只需升级 Home 和 Work。键盘两半、JP19 和 CirclePad 保持原版即可。

同一套普通 LisM 使用两个 1.69 英寸 Prospector。Home 开机前 15 秒可连接 JP19 与 CirclePad，Work 只接键盘。右手保留独立模式。继续使用 BLE、八层、42 个本体位置和 16 个模块位置、23 组默认组合键、Game 层 F/Z 续按、Device 滚动吸附、轨迹球独立 X/Y 补偿、64 步宏及原屏幕样式。

## R28 手机 USB 更新

在 Home、Work 已经运行 R28 后，用安卓 R28 App 在手机上确认安装，更新和重启后的版本核验都不需要键盘。应用包名沿用 com.linus.lismstudio，versionCode 为 29。

1. 先保存并备份配置。用数据线直连一只接收器，允许 USB 访问，进入「设备 → USB 固件更新」。
2. 核对角色及随附签名版本，点「检查并更新」和「确认更新此设备」。旧固件 R27 及更早版本首次更新时仍按提示解锁一次。若要完全不使用键盘，可以在电脑上双击接收器 Reset，进入启动盘，复制对应角色的 R28 UF2。
3. 进度到 100% 后保持手机供电和接线，等接收器自动重启。重新连接原接收器，点「核对重启后的版本」。如果回执丢失，先核对，避免重复安装。

只连接可信 USB 主机。固件根据有效 USB Studio 会话和接收器自身角色授权，不能识别手机应用的签名。BLE 和独立网页刷写通道继续执行原有授权。无需更新左右手及摇杆。

## 授权范围

安卓通过 USB1 配置握手后，使用同一标记标识接收器本机的更新请求。标记本身不授予权限。固件校验 Studio CDC、DTR、波特率、请求代次、会话有效期、本机角色及本次探测的 nonce。重新握手会清空本次传输状态。更新仍会校验签名、角色、版本、供电、输入空闲、未保存修改以及分片和完整镜像。更改配对、蓝牙转发、输入流登记和独立 DFU 端口的授权要求不变。

保留 R27 的 RAM 优化和 HID 队列。Home、Work 静态剩余内存分别为 36,488、41,700 字节，与 R27 相同。普通应用不写 Studio 快照和 NVS 设置区。不要使用 settings_reset。前台持续供电至重启，硬件不支持双镜像自动回滚。

[内存对比](verification/ram-compare.json) · [堆仿真](verification/heap-elf.json) · [指令对照](verification/input-elf.json) · [软件测试](verification/test-results.json)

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

完整检查另建清除镜像以验证边界。下面只编译和运行模拟，不涉及实际刷写。请勿把该清除镜像放进安装包。实际签名更新包可从配套发行包的 `signed-update/ota` 只读挂载到 `/ota`。没有该目录时可略过依赖签名包的最后两行测试。

```sh
docker run --rm --platform linux/amd64 --network none \
  -e PYTHONDONTWRITEBYTECODE=1 -v "$PWD/deps:/deps:ro" -v "$PWD:/work" \
  -v "$PWD/../signed-update/ota:/ota:ro" -w /work \
  zmkfirmware/zmk-build-arm:4.1-branch bash -ec '
    python3 build_local.py reset
    python3 tests/verify_candidate.py
    bash tests/run_r27.sh core
    python3 tests/usb_receiver_update.py
    bash tests/run_r27.sh delivery
    python3 tests/ota_host.py --from-r27'
```

`tests/run_r27.sh` 同时调用共用测试和本版新增测试。`verification/keymap-and-provenance.json` 记录发行时的镜像摘要及三主控键位对照。`tests/inspect_r*.py` 属于旧版本的复盘脚本，可能引用外部历史包。构建标识是 `source/` 和 `build_local.py` 的 SHA-256 前 16 位。各二进制的文件摘要另行核验。

### 维护

`source/src/studio` 管理版本迁移、设置、射频及事务，`source/src/ota` 管理分片校验与安装。保留专用 Studio 快照区 `0xe4000` 和原 NVS `0xec000`，各 32 KiB。Home 静态链接余量约 35.6 KiB，运行峰值另计，保留分配失败处理和升级互斥。发布时只打包六个正常角色。私钥不可入库。

许可证及上游声明见 `source/LICENSE`、`source/TRACKBALL-NOTICES.txt` 和各模块目录。

### 离线对照 R27

使用 Python 3、unicorn 2.1.4 和 pyelftools 0.32。参数为已生成六种角色 ELF、DTS 和构建记录的 R27 固件工程目录。对应 R27 提交为 d069159005b55be8324cfedb9e4b1d7bf91e23d2。在构建容器中也可用 `python3 tests/usb_receiver_update.py ../r27` 对照两版的 USB 授权。

    python3 tests/heap_elf.py ../r27
    python3 tests/input_elf.py ../r27
    python3 tests/compare_r27.py ../r27

堆测试直接执行链接进固件的 sys_heap 函数。输入测试在模拟器中跳过时钟读取、活动定时器、滚轮模式和独立路由查询。USB 发送线程保持未启动状态，以单独比较入队开销。
