# LisM Studio R27 · 2026-12-30

基于 [R26](https://github.com/LinusJun/zmk-config-LisM/tree/codex/lism-studio-r26) 的 RAM 优化版，构建号为 `17993a66bf95ef5b`。继续使用 [R26 网页和安卓客户端](https://github.com/LinusJun/keeb-studio/tree/codex/lism-studio-r26)。[上游功能对照](UPSTREAM.md) 保留 R26 的审查记录。

同一套普通 LisM 使用两个 1.69 英寸 Prospector。Home 开机前 15 秒可连接 JP19 与 CirclePad，Work 只接键盘。右手保留独立模式。继续使用 BLE、八层、42 个本体位置和 16 个模块位置、23 组默认组合键、Game 层 F/Z 续按、Device 滚动吸附、轨迹球独立 X/Y 补偿、64 步宏及原屏幕样式。

## 安装

先备份各主控的设置。更新接收器时可只更新 Home 和 Work。右手、左手和两个摇杆有各自的内存优化，可以分别更新。请按角色选文件。电脑用 UF2，R26 客户端需手选本地 R27 .lismota 文件。传输到 100% 后仍需保持供电直至设备完成写入并重启。没有双固件自动回滚。

沿用 R26 的快照格式、NVS 位置和配对流程。常规镜像不覆盖设置分区。备份不含蓝牙密钥。请勿刷 settings_reset。升级后核对配对和自定义键位。本次只做软件验证，尚未上板。

## 内存与输入

单位为字节。静态余量按 ELF 末尾至 SRAM 末尾计算。运行时还要扣除堆管理开销和当时的分配。

| 角色 | R26 静态余量 | R27 静态余量 | 增加 |
|---|---:|---:|---:|
| Home | 15,624 | 36,488 | 20,864 |
| Work | 20,836 | 41,700 | 20,864 |
| 独立右手 | 112,700 | 127,932 | 15,232 |
| 左手 | 193,444 | 197,284 | 3,840 |
| JP19 或 CirclePad | 203,268 | 207,108 | 3,840 |

- 活动配置始终驻留内存。未保存修改按 96 字节分块，第一次修改时记录旧值。重复修改同一块复用原记录，部分还原后保留记录直到全部还原、放弃或成功保存。保存反馈失败时仍可重建最后确认的版本。配置比较和分配在右手按键路由锁外进行。
- 默认长按参数查询只构造请求的字节区间。客户端请求从 holdtap 起的 256 字节时无需申请整份 11,424 字节模型。通用导出和完整编辑保留单份临时模型。可视化与大模型操作继续互斥。
- 固件升级保留 256 字节分片缓冲，校验时按需申请 4,096 字节。安装前再次分配并固定到复位。申请失败会拒绝安装。关中断后的复制继续在 SRAM 运行。
- USB 报告队列维持 64 槽，每槽随已编译的 HID 类型定长。当前固件每槽从 76 字节减至 24 字节。保持 64 字节 USB 发送缓冲、96 槽 BLE 队列、线程栈、屏幕缓冲及刷新设置。接收器日志缓冲从 4,096 降到 2,048 字节，日志密集时可能更早丢失旧日志。
- 三个主控用已链接的 Zephyr 堆分配器做 Cortex-M4 仿真。Home 在已分配完整草稿时可再申请的最大连续块从 4,112 增至 24,968 字节。另行模拟 119 个独立修改批次加一份草稿，最大连续块为 10,584 字节。再预占 8,192 字节时仍有 2,424 字节。512 轮分配释放后回到起始可用大小。仿真独立运行，未模拟设备全部并发负载。
- 模拟按下和松开时的状态记录、轨迹球缩放，执行指令数与 R26 相同。Home 和 Work 的键盘 USB 入队指令数从 800 降至 181。只覆盖选定函数和测试输入，调度、射频和 USB 主机时序不在仿真范围内。实际端到端延迟、峰值、功耗、长时间稳定性和升级后配对需实机确认。

[内存对比](verification/ram-compare.json) · [堆仿真](verification/heap-elf.json) · [指令对照](verification/input-elf.json) · [软件测试记录](verification/test-results.json)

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
    bash tests/run_r27.sh core
    bash tests/run_r27.sh delivery'
```

`tests/run_r27.sh` 同时调用共用测试和本版新增测试。`verification/keymap-and-provenance.json` 记录发行时的镜像摘要及三主控键位对照。`tests/inspect_r*.py` 属于旧版本的复盘脚本，可能引用外部历史包。构建标识是 `source/` 和 `build_local.py` 的 SHA-256 前 16 位。各二进制的文件摘要另行核验。

### 维护

`source/src/studio` 管理版本迁移、设置、射频及事务，`source/src/ota` 管理分片校验与安装。保留专用 Studio 快照区 `0xe4000` 和原 NVS `0xec000`，各 32 KiB。Home 静态链接余量约 35.6 KiB，运行峰值另计，保留分配失败处理和升级互斥。发布时只打包六个正常角色。私钥不可入库。

许可证及上游声明见 `source/LICENSE`、`source/TRACKBALL-NOTICES.txt` 和各模块目录。

### 离线对照 R26

使用 Python 3、unicorn 2.1.4 和 pyelftools 0.32。参数为已生成六种角色 ELF、DTS 和构建记录的 R26 固件工程目录。对应 R26 提交为 719db9d8430a17152f2d80bd755e22c333bd9865。

    python3 tests/heap_elf.py ../r26
    python3 tests/input_elf.py ../r26
    python3 tests/compare_r26.py ../r26

堆测试直接执行链接进固件的 sys_heap 函数。输入测试在模拟器中跳过时钟读取、活动定时器、滚轮模式和独立路由查询。USB 发送线程保持未启动状态，以单独比较入队开销。
