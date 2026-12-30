# LisM Studio R30 · 当前稳定基线

构建号 `1977a927ec4a04b1`，分支 `codex/lism-studio-r30-stable`。本次冻结沿用 R30 镜像与签名。安卓 App 通过 USB 升级固件已由用户实测成功。此次反馈未区分接收器角色，未测量无线长期稳定性、实际延迟和线程栈峰值。原始软件测试报告保留构建时的标记。

[固件及签名包](https://github.com/LinusJun/zmk-config-LisM/tree/codex/lism-studio-r30-stable) · [Web、Android 与本地蓝牙桥](https://github.com/LinusJun/keeb-studio/tree/codex/lism-studio-r30-stable) · [基线与文件摘要](stable.json)

## 固件和升级

[六个角色的 UF2 与清单](signed-update/firmware/) · [蓝牙及手机 USB 更新包](signed-update/ota/) · [软件验证](verification/test-results.json)

已有 R28 或 R29 的左右手和摇杆可继续使用。逐只更新 Home 和 Work，先备份配置。安卓 USB 更新请等设备重启并核对版本。手工复制 UF2 时请核对角色，每次只复制对应的一份。保留配对时请勿刷清除设置的镜像。

本版沿用 R29 的配置和输入代码。构建标识为 `1977a927ec4a04b1`。Home 和 Work 分别升级即可。保留右手独立模式、左右手、摇杆、配对区、八层键位和组合键的原有逻辑。Home 开机前 15 秒可连接 JP19 和 CirclePad，Work 只接键盘。

## 实时屏幕

四排键格仍为 21×23 像素。键盘字母和数字使用由 Prospector 顶栏字库离线缩制的 11 像素字形。中央放大的单个字母和数字使用顶栏原字库。主行的长按提示仍为英文，层号仍在右上角。摇杆与轨迹球无底框，19 mm 选项会隐藏球右边紧邻的按键。

按下时按键与中央弹字同用层色，背景泼墨单独轮换颜色。键区最多同时保留三摊，最久约 550 ms。中央一次展示一个按键及两种漆色，同时触发时选位置编号最大的可见按键。弹字上限 280 ms，松开后约 100 ms 收起。特殊按键形状、边缘和键盘区边界会裁掉部分颜料。所有时间均以显示线程的实际调度为准。

Scanner 顶栏 GUI、ALT、CTL、SFT 为亮黄，CAP 与 Caps Word 为橙，NUM 薄荷绿。经典版保留原顶栏。两种配色的蓝牙槽位都只给当前选中的数字上色，1 天蓝、2 薄荷绿、3 亮黄、4 玫粉、5 淡紫。独立模式在线时保留绿色 BLE 和绿色描边，等待连接时显示原等待边框。

掩模存储在 Flash，沿用 36 行单缓冲、40,000 字节显示池和 36 字节动效状态。按键快照、轨迹球处理、输入队列与各线程栈保持不变。显示工作队列优先级由 5 调至 6，允许优先级 5 的蓝牙工作队列抢占。主动画每 33 ms 采样。对比 R29，扩大泼墨会增加局部重绘像素。空闲无变化时无连续动画重绘。

| 接收器 | R29 静态余量 | R30 静态余量 | R30 程序 Flash |
|---|---:|---:|---:|
| Home | 43,144 B | 43,144 B | 699,416 B |
| Work | 48,356 B | 48,356 B | 719,136 B |

## 软件核验范围

[链接结果](verification/ram-compare.json)、[堆测试](verification/heap-elf.json)、[输入指令数](verification/input-elf.json)、[显示池重放](verification/display-pool.json)。程序在 Cortex-M4 模拟器中抽测输入事件、轨迹球和 USB 报告入队，跳过计时、活动计时器、滚轮模式和独立路由查询，USB 工作线程未启动。测试只覆盖指定路径，未测真实 BLE、SPI、按键和轨迹球延迟。显示池测试把 64 位主机仿真中同时存活的最大请求集合放入已链接的固件内存池，验证一次分配和回收。运行中的历史碎片、长期实机峰值和背光效果仍需上板确认。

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
  -v "$PWD/signed-update/ota:/ota:ro" -w /work \
  zmkfirmware/zmk-build-arm:4.1-branch bash -ec '
    python3 build_local.py reset
    python3 tests/verify_candidate.py
    bash tests/run_r27.sh core
    python3 tests/usb_receiver_update.py
    python3 tests/ble_queue.py
    python3 tests/stack_frames.py
    bash tests/run_r27.sh delivery
    python3 tests/ota_host.py --from-r27
    python3 tests/ota_host.py --from-r28
    python3 tests/ota_host.py --from-r29
    bash tests/run_keyview.sh'
```

`tests/run_r27.sh` 同时调用共用测试和本版新增测试。`verification/keymap-and-provenance.json` 记录发行时的镜像摘要及三主控键位对照。`tests/inspect_r*.py` 属于旧版本的复盘脚本，可能引用外部历史包。构建标识是 `source/` 和 `build_local.py` 的 SHA-256 前 16 位。各二进制的文件摘要另行核验。

### 维护

`source/src/studio` 管理版本迁移、设置、射频及事务，`source/src/ota` 管理分片校验与安装。保留专用 Studio 快照区 `0xe4000` 和原 NVS `0xec000`，各 32 KiB。Home 静态链接余量约 42.1 KiB，运行峰值另计，保留分配失败处理和升级互斥。发布时只打包六个正常角色。私钥不可入库。

许可证及上游声明见 `source/LICENSE`、`source/TRACKBALL-NOTICES.txt` 和各模块目录。

### 对照 R29

安装 Python 3、unicorn 2.1.4 和 pyelftools 0.32。参数为保留 ELF、配置及构建记录的 R29 固件根目录。先按上文完成 R30 构建和验证。参考旧版本的独立测试脚本保留用于历史对照。

    python3 tests/heap_elf.py ../r29
    python3 tests/input_elf.py ../r29
    python3 tests/compare_r29.py ../r29
    python3 tests/display_pool.py

`tests/run_keyview.sh` 在同一绘图代码下比较 36 行与 48 行两种缓冲。每种角色、主题和轨迹球宽度都保存 300 帧 RGB565 序列，逐帧比较局部刷新与独立的完整重绘。按客户端 README 的目录结构运行预览生成器，可从这些序列重建预览，需要 NumPy 和 Pillow。


### 预览与字形

`verification/r29` 是连续两代共用的重放路径。动画来自本次构建使用的 OPERATOR 和键盘绘图代码，按键、连接、锁定状态、电量和 WPM 是模拟输入。演示中六个顶栏状态可同时亮起，便于检查高亮。恢复默认或改变键位不会由动画触发。重新生成掩模可执行 `python3 source/tools/keyview_splash.py`。字体生成器为 `python3 source/tools/keyview_gridnik.py workspace/display-work/boards/shields/prospector_adapter/src/fonts/FG_Medium_20.c`。这两份生成资源已存入源码中，正常编译可直接使用。

### 队列和栈检查

可在上述离线构建容器内运行下列命令。

    python3 tests/ble_queue.py
    python3 tests/usb_snapshots.py
    python3 tests/stack_frames.py

USB 报告队列 64 项，蓝牙主机报告队列 96 项，分体位置队列 96 项。USB 过载时先发全松开，再按最新状态恢复，期间的短按和相对位移可能丢失。蓝牙仅在相邻、同连接、同按键状态及数值范围允许时合并位移，不主动等待 24 ms。新包不能合并且队列已满时，或在途通知超过 1.5 秒没有完成时，会请求断开对应主机连接。它与左右手到接收器的蓝牙链路分开。模拟用强制阻塞覆盖这些路径，不代表日常已出现溢出或断开。

测试用真实队列源码及模拟驱动。栈报告是编译器给出的单个函数开销，不涵盖嵌套调用、抢占、中断或真机线程水位。R30 未收缩线程栈或队列。若需评估实际余量，应在长时间连按、快速滚动并切层时采集各队列的峰值、重试、溢出及线程最小剩余栈。

### 复现 R30

构建标识由 `source/` 及 `build_local.py` 的字节共同决定。固定的签名包只匹配本次发行。重新编译时请核对镜像清单，改过的固件应递增版本并重新签名。用于测试的清除镜像不随基线发布。签名私钥不在仓库内。
