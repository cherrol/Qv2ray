# qxray

qxray 是一款基于 Qt 6 的桌面代理客户端，默认使用 Xray 内核，支持 Windows、Linux 和 macOS。

## 快速上手

1. 从 Releases 页面选择对应平台的包，按下表启动。桌面安装包已配好 Xray-core 和 GEO 数据。
2. 启动 qxray，点击「导入」添加节点，或在「分组」中填写订阅地址并更新订阅。
3. 双击节点连接。如需启用系统代理，在托盘菜单中选择「将 qxray 设为系统代理」。

| 平台 | 启动方式 |
| --- | --- |
| Windows x64 | 运行安装程序后打开桌面快捷方式，或完整解压便携包并双击 `qxray.exe`。 |
| Debian amd64 | 使用软件安装器打开 `Bundled.deb`。安装后从应用菜单启动 qxray，包内带有独立的 Qt 运行库。 |
| 其他 Linux x64 | 授予 AppImage 执行权限后打开。没有 FUSE 时可解压 `tar.zst` 并运行 `AppRun`。 |
| macOS Intel | 打开 DMG，将 qxray 拖到“应用程序”后启动。 |

发行版原生构建和普通源码构建需自行准备核心。如果使用 V2Ray-core v5，请在「首选项 → 内核设置」中指定核心和 GEO 数据路径。

[源码构建](docs/build-toolchain.md) · [GPL-3.0-or-later](LICENSE) · [第三方致谢](assets/credit.html)
