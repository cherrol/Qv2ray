# Linux 通用便携包

`package-portable.mjs` 把已经安装好的 Qv2ray 运行时与官方核心、Qt 依赖打包成两个内容相同的产物：

| 产物 | 用途 |
| --- | --- |
| `Qv2ray-<version>-linux-x64.AppImage` | 单文件桌面运行；需要系统可挂载 AppImage（通常由 FUSE 提供） |
| `Qv2ray-<version>-linux-x64.tar.zst` | 解压即用；不依赖 FUSE，适合无 FUSE/无权限挂载的环境 |
| `Qv2ray-<version>-linux-x64.sha256` | 上述两个产物的 SHA-256 校验和 |

这里的“通用”指同一份 x86_64 包面向多种现代 Linux 发行版，而不是自带整个操作系统或覆盖所有 CPU 架构、所有历史发行版。包内自带 Qt、OpenSSL、gRPC/Protobuf、cURL、xcb 平台插件与两个核心；内核、兼容的 glibc（基线 2.35）、X11 或 XWayland 显示服务，以及 OpenGL/EGL/GLX、libxcb、fontconfig/freetype 等标准图形运行库、字体和 GPU/软件光栅化驱动仍由宿主提供，不随包捆绑。当前矩阵只产出 `x64`；Ubuntu 20.04、CentOS/RHEL 7 等 glibc 更旧的系统不在该基线内；aarch64 需要单独的清单、Qt 构建与 CI runner。

## 获取产物

工作流 [`.github/workflows/build-qv2ray-cmake.yml`](../../.github/workflows/build-qv2ray-cmake.yml) 在以下时机运行：

- 发布 GitHub Release；
- 在 Actions 页面手动 `workflow_dispatch`。

普通 push 不会自动运行该工作流。手动运行时版本名取自所选 ref（不是 `makespec` 版本），正式版资产请以 Release 构建为准。打包版本名仅允许字母、数字和 `. _ + -`；请选择名称符合该规则的分支或 tag，否则打包会拒绝不合法的文件名。

每次运行可在该次 workflow run 的 **Artifacts** 中下载 `.portable` 归档，其中包含 AppImage、tar.zst 和 `.sha256`；`RelWithDebInfo` 与 `Release` 各有一份。发布 Release 时，`Release` 构建类型、Qt 6.12.1 的 Linux x64 任务还会把这三个文件附加到对应 tag 的 Release 资产。

## 使用

```sh
# AppImage（如果系统提供 FUSE）
chmod +x Qv2ray-3.0.1-linux-x64.AppImage
./Qv2ray-3.0.1-linux-x64.AppImage

# AppImage 无法挂载时可提取后运行，或改用 tar.zst
APPIMAGE_EXTRACT_AND_RUN=1 ./Qv2ray-3.0.1-linux-x64.AppImage

tar --zstd -xf Qv2ray-3.0.1-linux-x64.tar.zst
./Qv2ray-3.0.1-linux-x64/AppRun

# 在同一目录校验两个下载物
sha256sum -c Qv2ray-3.0.1-linux-x64.sha256
```

包内不包含宿主图形栈，无需安装 Qt 或编译工具，但需要在桌面会话或等价的环境中运行。在最小 Ubuntu 22.04 环境中，可用以下标准图形运行库与字体包补齐依赖（常规桌面安装通常已经具备；本次干净环境验证也使用了这一包集合）：

```sh
sudo apt-get install --no-install-recommends \
  libgl1 libegl1 libglx0 libopengl0 libgl1-mesa-dri \
  libx11-6 libx11-xcb1 libxcb1 libfontconfig1 libfreetype6 libexpat1 \
  libuuid1 zlib1g fonts-dejavu-core ca-certificates
```

配置与日志仍保存在每个用户自己的 Qv2ray 配置目录，不写入安装包目录。需要把配置也随目录携带时，可创建一个可写目录，并在启动前设置 `QV2RAY_CONFIG_PATH=/path/to/config`；该变量指向配置目录而不是配置文件。目录不存在时会尝试创建，父目录必须可写。tar.zst 应解压到可写位置；运行时程序目录本身不需要 root 写入权限。

AppImage 每次启动的临时目录可能不同：FUSE 挂载使用 `/tmp/.mount_*`，`APPIMAGE_EXTRACT_AND_RUN=1` 提取运行使用 `/tmp/appimage_extracted_*`。使用内置核心时，Qv2ray 启动会把配置中仍指向旧 AppImage 临时目录的内置核心与资源路径重定位到本次挂载目录并保存，所以升级、移动 AppImage 或重新提取后不用手动改路径。用户手动选择的其他核心路径和非临时安装路径不会被改写。

## 包内内容与默认核心

打包脚本从 `build/AppDir` 复制运行时，再用 `linuxdeploy` 与 Qt 插件收集 Qt、OpenSSL（Qt TLS 后端使用）、xcb 平台插件等运行库，并从官方归档解出完整核心：

- `usr/share/qv2ray/core/xray/xray`、`geoip.dat`、`geosite.dat`：Xray-core `v26.11.9`；
- `usr/share/qv2ray/core/v2ray-v5/v2ray`、`geoip.dat`、`geosite.dat`、`LICENSE`：V2Ray-core v5（v2fly）`v5.53.0`；
- `usr/share/qv2ray/lang`：应用翻译；Qt 自带翻译与 `usr/translations` 由 linuxdeploy 处理；
- `AppRun`、desktop 文件、hicolor 图标及 AppImage 根目录图标。

两个核心与构建工具的下载地址、版本和 SHA-256 固定在 [`dependencies.json`](dependencies.json)。`tar.zst` 顶层的 `AppRun` 是薄启动器，先导出 `APPDIR` 再调用 `AppRun.real`（linuxdeploy 生成的启动器/可执行文件），使解压后的目录按自身位置解析资源。

Linux workflow 使用 `-DQV2RAY_BUNDLED_CORES=ON` 编译。**新建的配置**因此把默认核心指向包内 `usr/share/qv2ray/core/xray/xray`，资源路径指向同目录；已有配置的 `kernelConfig` 不会整体迁移，只有 AppImage 检测到旧临时挂载中的内置核心/资源路径时会自动重定位到当前挂载，其余保存的核心路径保持不变。要改用随包的 v2fly，在 **首选项 → 内核设置** 中把核心路径改到 `.../usr/share/qv2ray/core/v2ray-v5/v2ray` 并选择 V2Ray-core v5。没有该编译选项的普通源码构建、Debian 系统和 macOS 仍默认使用配置目录下的 `vcore/`。

## 本地构建

先按工具链文档在 Ubuntu 22.04 上安装依赖、Qt 6.12.1 与 Node.js 24，并在构建目录中完成安装（使用 `-DQV2RAY_BUNDLED_CORES=ON` 和 `-DCMAKE_INSTALL_PREFIX=<build>/AppDir/usr`）。随后在仓库根目录运行：

```sh
export QMAKE=/opt/Qt/6.12.1/gcc_64/bin/qmake   # 也可使用 PATH 中的 qmake6/qmake
node packaging/linux/package-portable.mjs \
  --version 3.0.0-pre.4 \
  --appdir build/AppDir \
  --output build/artifacts \
  --cache build/linux-downloads \
  --stage build/linux-staging
```

脚本需要 `unzip`、`zstd`、GNU `tar`（支持 `--zstd`）、`desktop-file-validate`（可选，仅用于提示）；`linuxdeploy` 需要 `patchelf` 等常见 ELF 工具。工具在 `--cache/tools` 中校验后运行，设置 `APPIMAGE_EXTRACT_AND_RUN=1`，所以构建阶段不需要 FUSE。使用可选的显式参数可以保留自己的目录布局；不传 `--version` 时读取 `makespec/VERSION` 与 `VERSIONSUFFIX`。

## 更新核心或打包工具

1. 修改 `dependencies.json` 中对应条目的 `version`、`url`、`sha256`（核心还需核对归档内可执行文件与资源文件名、许可证）。
2. 下载并核对归档内确有 `xray`/`v2ray`、GEO 数据及对应许可证。v2fly 的官方 zip 不带 `LICENSE`，清单单独锁定其版本标签下的 MIT 许可证文件。
3. 在 Ubuntu 22.04 上重跑完整打包，并至少验证：新配置能选中内置 Xray；两个核心的 `version`/`--version` 正常；在没有 Qt/编译工具、只有标准图形运行库的干净 Ubuntu 22.04 环境中 AppImage 与 tar.zst 均可启动；AppImage 读到旧临时挂载路径的配置时会将其重写为当前挂载。
4. 两个 linuxdeploy 工具目前固定到 upstream `continuous` 的某次构建的归档哈希，而不是可变标签名。上游更新归档后旧哈希会下载校验失败，这是有意的供应链检查：确认变更后更新清单哈希与版本说明，不要跳过校验。

运行时依赖与核心的版本事实以 `dependencies.json` 和 `docs/build-toolchain.md` 为准；Windows 便携包仍使用独立的 `packaging/windows/cores.json`，两边不会共用 URL 或哈希。
