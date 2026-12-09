# 通过 CSI 接线在线更新 C778 固件

在已实测的 Raspberry Pi 5 CAM/DISP 0 上，工具通过 CSI 排线中的 I²C
控制线烧录 LT6911UXE。烧录期间保持 C778 供电和排线连接，先退出正在占用
CSI 采集的程序。此过程可以在没有 HDMI 信号时完成。

工具校验芯片 ID，逐字节比对 32 KiB Flash 固件区，擦除前备份原内容，写入后再
逐字节回读校验。请按板卡、接线及输出模式获取配套的厂商 HEX，仓库不包含固件文件。

## 操作步骤

先[加载 Pi 5 CSI0 驱动和设备树](../README.zh-CN.md)。空片未绑定时可用
`./scripts/load.sh --allow-unbound` 加载同一个设备树。

```sh
make firmware
./scripts/c778-hex-to-bin.py /path/to/LT6911UXE.hex ./target.bin
sudo ./scripts/c778-firmware.sh check ./target.bin
sudo ./scripts/c778-firmware.sh update ./target.bin ./original-flash.bin
```

`check` 的退出码 0 表示 Flash 和运行版本都匹配，2 表示 Flash 内容不同，
3 表示 Flash 匹配但仍需复位 C778，1 表示操作异常，5 表示芯片未应答。
如果镜像已经匹配，`update` 会跳过写入。写入完成后退出码 3 或 4 表示
等待激活。备份路径必须是新文件。若回读校验失败，保持模块供电，先查看日志和备份。

写入通过校验后，**复位 C778 模块本身**，可以拉动已接线的 RSTN 或给模块
5 V 断电再上电。Pi 重启可能持续给模块供电，Pi 本身无需重启。模块复位后再跑
`check`，返回 0 后启动音视频采集。

本次实测为 Pi 5 CSI0、I²C 10、地址 `0x2b`、芯片 ID `0x2102`。生产固件
`26120801` 的 Flash CRC 为 `0xB1`，修正读模式后 32 KiB 回读完全一致。
给 C778 重新上电后验证了 CSI0 的 4K60 预览及 I²S 双声道回环。

## 工厂测试镜像

先安装已有的[工厂测试流程](pi5-audio-factory.md)，再把批准的生产 HEX
安装到私有测试镜像。

```sh
make firmware
sudo ./factory/install-firmware.sh pi /path/to/production.hex
```

开机进入桌面后，测试器先检查固件。空片或不同固件会触发「正在烧录 C778 固件，请勿断电」。
原固件区备份在 `/var/lib/c778-firmware/`。写入并校验后，画面会等待 C778
启动目标固件，再自动开始音视频测试。匹配的模块直接进入测试，无需重新擦写。

若工装接有可控 RSTN 或模块电源，可提供由 root 所有、可执行的
`/etc/c778-firmware/reset-module` 来自动复位。现有接线若没有受控复位，
在屏幕提示后只给 C778 断电再上电，Pi 会继续等待并在确认版本后自动进入测试。
日志可用 `sudo journalctl -u c778-factory-firmware.service -b` 查看。
