# 构建工具链与依赖供给

## 发布前验证

可手动运行 [Release preflight](../.github/workflows/release-preflight.yml)。它会校验版本、依赖清单、
配置恢复工具，在 Debian trixie 的 Qt 6.8 环境构建并运行 CTest，也会在 Windows 上测试升级配置保护。
预检不发布产物，也不会运行旧版卸载程序。

启用 `BUILD_TESTING` 后可以显式构建 `benchmark_profiles`。在仓库根目录运行
`<构建目录>/test/benchmark_profiles`，可选参数为 `1000` 或 `5000`。默认依次测量两种规模，
每组输出一行 JSON。基准使用本地模拟数据，无需真实订阅。这项基准测量写入后重读的耗时和配置管理器
切换指标的开销，不覆盖冷启动、窗口绘制或真实网络请求。

节点列表另有离屏测试。构建启用 Qt Widgets 的 `connection_list` 目标后，设置环境变量
`QT_QPA_PLATFORM=offscreen` 和 `QXRAY_TEST_ROWS=5000`，再运行
`ctest --test-dir <构建目录> -V -R qxray_TEST_connection_list`。输出中的 `first_paint_ms`
从创建列表模型开始，计入显示视图及首次处理事件，`protocol_search_ms` 计入筛选后的事件处理。
该测试还会检查排序、滚动、就地改名和共享节点的分组关系。默认使用 100 行，最多 10,000 行。
比较性能时应使用相同构建模式、Qt 版本和节点数量，并避开并行编译时段。

本文记录 qxray 主线的可复现构建入口。发布产物中的依赖版本与许可证仍以
[`sbom.cdx.json`](../sbom.cdx.json) 和 [`SECURITY.md`](../SECURITY.md) 为准。

## 基础要求

- CMake **3.28 或更新版本**，使用 `CMakePresets.json`（schema v6）。
- Ninja。CI 构建矩阵固定使用 CMake 4.5.1 与 Ninja 1.13.2，由 Python 3.12 的
  `cmake`、`ninja` wheel 安装，Ubuntu、macOS 和 Windows 共用同一版本；Debian 打包
  容器使用目标发行版的工具链（trixie 为 CMake 3.31.6、Ninja 1.12.1）。
- 支持 C++17 的编译器。Windows 使用 VS 2022 v143（MSVC 14.4x）与 vcpkg
  manifest。Qt 最低要求 **6.8**：构建矩阵与 Windows 安装包固定使用 **6.12.1**
  （路径由 `CMAKE_PREFIX_PATH` / `Qt6_DIR` 指定）；Debian 打包使用目标发行版的
  Qt 6（trixie 为 **6.8.2**，unstable 为 **6.11.2**）。主线只支持 Qt 6；
  `qxray_QT6=OFF` 会直接报错，不再保留 Qt 5 构建分支。
- 测试需要 Python 3.12；安全清单脚本只依赖 Python 标准库，OSV 查询需要网络。

根项目不再设置全局 `CMAKE_POLICY_VERSION_MINIMUM`。历史问题中，第三方
`yaml-cpp` 仍声明 CMake 3.4；在 CMake 4+ 下，根 CMakeLists 仅对该子目录临时
设置兼容值并在返回后恢复。升级或替换该源码快照后应删除此兼容块，而不是重新
提高兼容开关的作用范围。

## 使用预设

在已加载编译器环境的终端中：

```sh
cmake --preset release -DCMAKE_PREFIX_PATH=/path/to/Qt/6.12.1/compiler
cmake --build --preset release --parallel
ctest --preset release
```

`debug` 预设的构建目录与缓存相互独立。输出分别在
`build/presets/release` 和 `build/presets/debug`，安装前缀在各自的 `install`
目录。也可以覆盖安装前缀：

```sh
cmake --preset release -DCMAKE_INSTALL_PREFIX="$PWD/build/stage"
```

Qt 安装必须包含 Core、Gui、Network、Widgets、Svg 及 Linguist/Tools；
缺少 Qt6Linguist 时配置会在 `cmake/translations.cmake` 的 `find_package` 失败。
本轮 Windows x64 Release 验证使用 Qt 6.12.1、VS 2022 和本地 vcpkg 依赖。31 项 CTest
全部通过，覆盖模拟系统代理、Qt 离屏节点列表、配置读写、订阅更新和本机 Xray 回环测试。
实际系统代理切换、安装覆盖及 Linux、macOS 构建仍需在对应环境验证。

### 历史验证记录

Windows x64 曾使用 Qt 6.12.1、VS 2022、CMake 4.5.1、Ninja 1.13.2 完成全新配置、
构建与安装；18 个 CTest 全部通过，并实际启动 GUI 验证两个内置 v5 插件已加载。
移除 V2Ray-core v4 与旧 `libs/` 预构建依赖后，又在同一 Windows x64 环境完成增量构建、
安装与测试，18 个 CTest 仍全部通过；便携包与 NSIS 安装包均已重新生成。便携包现有
107 个归档条目（含可执行文件及 GEO 数据），只含 Xray-core 与 V2Ray-core v5。
Linux/macOS 构建矩阵、Windows 便携/安装包工作流与 Debian 打包工作流已按新的 Qt 基线
更新。Debian 13 (trixie) 已使用系统 Qt 6.8.2、gcc 14.2.0、CMake 3.31.6、Ninja 1.12.1
和发行版 gRPC 1.51.1 / Protobuf 3.21.12 / cURL 8.14.1 / OpenSSL 3.5.9 完成配置与
构建（开启测试的完整构建 365 个目标、打包配置 282 个目标，均 0 错误），20 个
CTest 全部通过（Linux 比 Windows 多
`kernel_validation` 与 `icmp_sequence` 两项）。`dpkg-buildpackage -us -uc -b` 生成
`qxray_3.0.0~pre.4-1_amd64.deb`（1.8 MB，另有 `qxray-dbgsym_3.0.0~pre.4-1_amd64.deb`）；
`lintian --color never --fail-on error` 对 `.changes` 报告零个标签（pedantic 检查同样
为零），`appstreamcli validate-tree --no-net` 与 `desktop-file-validate` 通过。解包后的
无界面冒烟测试中，`qxray --version` 输出 `qxray 3.0.0-pre.4`；`QT_QPA_PLATFORM=offscreen`
启动加载了两个内置 v5 插件、翻译，并完成配置创建和干净退出。上述历史结果仅对应当时的版本和环境。

Windows 原生运行时（OpenSSL、cURL、gRPC、Protobuf 及其传递依赖）由
[`vcpkg.json`](../vcpkg.json) 与 [`vcpkg-configuration.json`](../vcpkg-configuration.json)
管理，基线锁定在 `128b6e2fda15c95abecae4d5185bdb97510e2903`。vcpkg 使用
`packaging/vcpkg-triplets/x64-windows.cmake`（VS 2022 v143、动态 CRT、动态库）
和 `packaging/vcpkg-overlay/` 中的 OpenSSL 4.1.1、gRPC 1.86.1、re2 兼容补丁。
两个 Windows 工作流会在配置前从清单读取 `builtin-baseline`，并将该提交抓取到
runner 预装的浅克隆 vcpkg 中，避免因基线提交不在本地历史而解析失败。
在有网络和 vcpkg 的环境中，从 Visual Studio Developer Command Prompt 首次配置：

```powershell
cmake --preset release `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows `
  -DCMAKE_PREFIX_PATH=C:/Qt/6.12.1/msvc2022_64
cmake --build --preset release --parallel
ctest --preset release
cmake --install --preset release
```

工具链会把清单安装到构建目录的 `vcpkg_installed/x64-windows`，并自动把
vcpkg 的共享库复制到目标可执行文件旁，安装后的包不依赖开发机的 `PATH`。
已有独立安装树时可设置 `-DVCPKG_INSTALLED_DIR=...` 和
`-DVCPKG_MANIFEST_INSTALL=OFF` 复用；升级依赖时应更新清单/overlay、重新生成
`sbom.cdx.json` 并在干净目录重建。Linux 使用系统开发包，Intel macOS CI 在
独立的 micromamba 环境中安装 C++ 依赖。仓库不再包含 `libs/deps`、`libs/tools`、`libs/x64-windows`、
`libs/Qt` 等预构建目录，也不提供旧的依赖下载脚本或回退分支。Android 配置中引用
旧 `libs/tools` 的路径同样已删除；该平台未纳入本次验证。

Windows 测试如果在用户级临时目录下出现 `QTemporaryDir::isValid()` 失败，请把
`TEMP` 和 `TMP` 指向一个足够短且可写的目录，再把 Qt 与 vcpkg 的 `bin` 目录加入
`PATH`。例如在 PowerShell 中运行：

```powershell
$env:TEMP = "$PWD/build/temp"
$env:TMP = $env:TEMP
$env:PATH = "$PWD/build/presets/release/vcpkg_installed/x64-windows/bin;" +
            "$env:QT_ROOT_DIR/bin;$env:PATH"
ctest --preset release --output-on-failure
```

## Linux 与 Debian 打包

Linux 使用发行版提供的 Qt 6.8+、gRPC、Protobuf、cURL、OpenSSL 与 xkbcommon，不经过
vcpkg。Debian 的 `libprotobuf-dev` 与 `libcurl4-openssl-dev` 不提供 CMake CONFIG
包，`cmake/backend.cmake` 与 `cmake/libcurl.cmake` 会回退到 CMake 内置的
`FindProtobuf` / `FindCURL` 模块；Ubuntu 24.04 的 `libssl-dev` 同样不提供
`OpenSSLConfig.cmake`，根配置优先查找 OpenSSL 的 CONFIG 包，缺失时回退到内置的
`FindOpenSSL` 模块并校验 `OpenSSL::Crypto` 目标存在。Ubuntu 22.04 的 `libgrpc++-dev`
也没有 CMake CONFIG 包，此时 `cmake/backend.cmake` 回退到 `cmake/FindgRPC.cmake`，
通过 pkg-config 找到 `grpc++` 并定位 `grpc_cpp_plugin`。`Q_DECLARE_METATYPE` 也已按
GCC 要求移出 `qxrayPlugin` 命名空间。

Debian 13 (trixie) 直接使用系统 Qt 6.8.2 构建与打包。`debian/control` 声明了全部
Build-Depends，可用 `mk-build-deps` 安装后再打包：

```sh
sudo apt-get install devscripts equivs fakeroot
sudo mk-build-deps --install --remove \
  --tool "apt-get -o Debug::pkgProblemResolver=yes --no-install-recommends -y" \
  debian/control
dpkg-buildpackage -us -uc -b
lintian --fail-on error ../qxray_*.changes
```

`dpkg-buildpackage` 在源码目录的上级目录生成例如 `qxray_3.0.0~pre.4-1_amd64.deb`
与自动生成的 `qxray-dbgsym_3.0.0~pre.4-1_amd64.deb` 等文件。包内包含
`/usr/bin/qxray`、desktop、AppStream metainfo（`com.github.qxray.metainfo.xml`）、
hicolor 图标、`qxray.1` man page 与文档/版权文件；翻译内嵌在可执行文件中
（`-Dqxray_EMBED_TRANSLATIONS=ON`，不安装 `share/qxray/lang`）。发布工作流只附加
主 `.deb` 与 `.sha256`，调试符号保留在 CI 产物中。`debian/rules` 不运行测试
（`BUILD_TESTING` 默认关闭）；测试请另行配置并执行：

```sh
cmake --preset release
cmake --build --preset release --parallel
ctest --preset release --output-on-failure
```

CI 的 Debian 工作流在 `debian:trixie` 与 `debian:unstable` 容器中原生构建，直接使用
目标发行版的 Qt（trixie 6.8.2、unstable 6.11.2），产物仅供 CI 检查。
正式发布的 `qxray-<version>-Debian-amd64-Bundled.deb` 使用 Linux 通用包中的 Qt、
Xray 和 GEO 数据，见 [桌面安装包](../packaging/linux/README.md#debian-桌面安装包)。
Ubuntu 24.04 的 Qt 6.4
低于最低要求，不在支持范围内。`build-qxray-cmake.yml` 的 Linux 矩阵则运行在
Ubuntu 22.04 上，通过 install-qt-action 使用 Qt 6.12.1；选择它作为通用包的构建
基线是为了以较旧的 glibc 2.35 产出可在更多现代发行版上启动的二进制。glibc 明显
更旧的发行版不在该产物承诺范围内。

Linux 矩阵的打包步骤通过 `node packaging/linux/package-portable.mjs` 从已安装的
`build/AppDir` 生成随包携带 Qt 等运行时的 `qxray-<version>-linux-x64.AppImage` 与
`qxray-<version>-linux-x64.tar.zst`，以及同时覆盖两者的 `.sha256`。
Xray-core `v26.12.22` 和 linuxdeploy/Qt 打包工具从
`packaging/linux/dependencies.json` 的固定 URL 与 SHA-256 下载校验；Qt 自带库、
OpenSSL、gRPC/Protobuf、平台插件、翻译与核心一起进入包内。glibc 与宿主图形运行库
（OpenGL/EGL/GLX、X11/xcb、fontconfig/freetype 等）仍需系统提供，所以不是脱离
发行版图形栈的完全自包含包。tar.zst 为无法挂载 AppImage 或没有 FUSE 的系统提供
解压即用的同一运行时。Linux 便携构建启用 `-Dqxray_BUNDLED_CORES=ON`，新建配置默认
使用包内 Xray；已有配置不会整体迁移，但 AppImage 启动时会把配置中指向旧临时挂载目录
的内置核心/资源路径重定位并保存到当前挂载，自定义路径保持不变。完整触发方式、运行方法、
基线边界与 pin 更新步骤见
[Linux 通用便携包](../packaging/linux/README.md)。

Qt 6.12 的桌面基础包已内置 Qt Svg 与 Qt Linguist Tools，不再作为独立 `modules`
选择；其 Windows 仓库也改为按架构拆分目录。但 Qt 6.12.1 的 `lrelease` 动态链接
`libQt6Qml.so.6`，仅装基础归档时生成 `.qm` 会失败；Linux 工作流因此额外用 aqt
安装 `qtdeclarative` 归档，本地用 aqtinstall 构建时也要安装它。在上游 aqtinstall
发布包含该布局支持的版本前，`build-qxray-cmake.yml` 与 `nsis.yml` 均通过
install-qt-action 的 `aqtsource` 固定到提交
`4c759852b1108cc801d8e24979136b895b5155d4`。升级 Qt 或移除
该固定时需同步修改两个工作流，并验证 Windows、Linux 与 macOS 构建。

## macOS Intel 桌面包

macOS 开启 `qxray_BUNDLED_CORES`，安装 Qt 应用后运行
`python3 -B packaging/macos/bundle.py prepare build/installed/qxray.app`。
脚本校验内核、GEO 文件、动态库和应用签名。生成 DMG 后，使用
`python3 -B packaging/macos/bundle.py verify /Volumes/挂载点/qxray.app` 检查只读副本。
未配置开发者身份时仅使用临时签名，未进行 Apple 公证。

## 依赖版本的单一事实来源

| 层次 | 来源 | 约束 |
| --- | --- | --- |
| Git 子模块 | `.gitmodules` 与各子模块 gitlink | 新版迁移应固定到明确提交或发行标签 |
| 源码快照 | `3rdparty/*/UPSTREAM.md`、`tools/security/dependency-pins.json` | 记录上游 URL、版本、提交及许可证 |
| Qt 6 扩展与兼容补丁 | `3rdparty/QJsonStruct`（`dev` d9970466）、`src/plugin-interface`（`interface-v5` f576dcd7） | 随父仓库 vendored（并登记于 `tools/security/dependency-pins.json`）；QJsonStruct 兼容层、v5 宿主/内置插件及本地 ABI 适配随树保存，不能当作纯上游版本 |
| Windows 原生运行时 | `vcpkg.json`、`vcpkg-configuration.json`、`packaging/vcpkg-overlay/` | manifest 基线 + overlay；版本写入依赖 pins 与 SBOM |
| Windows 便携包核心 | `packaging/windows/cores.json` | 锁定内置 Xray-core 的版本、下载 URL、SHA-256 与归档内路径；V2Ray-core 不内置，脚本据此生成 SBOM |
| macOS 应用核心 | `packaging/macos/cores.json` | 固定 Intel 版核心及校验值，分别安装到 Helpers 与 Resources |
| Linux 通用包核心与打包工具 | `packaging/linux/dependencies.json` | 锁定 Linux x64 的 Xray-core 以及 linuxdeploy / Qt 插件的归档 URL、SHA-256 和包内路径；V2Ray-core 不内置 |
| Debian 打包依赖 | `debian/control`（`mk-build-deps` 按目标发行版解析） | Qt 6.8+、gRPC、Protobuf、cURL、OpenSSL、xkbcommon 等由 Debian trixie/unstable 提供；发行版包版本不写入 Qt-only 的 `ci_toolchain` |
| SBOM / 漏洞报告 | `sbom.cdx.json`、`.cache/security/osv-report.json` | 由脚本生成，不手工改版本事实 |

迁移依赖时先更新锁定的版本/提交及来源记录，再更新源码或用系统包替换，最后
重建并重新生成 SBOM：

Windows 核心版本更新请使用 `packaging/windows/README.md` 的流程；SBOM 生成器直接读取
`packaging/windows/cores.json`，普通源码构建仍由用户提供核心，不下载或捆绑核心。

```sh
python tools/security/dependency_audit.py sbom
python tools/security/dependency_audit.py check-sbom
python tools/security/dependency_audit.py osv
```

CI 的 Qt、MSVC toolset、Python 与 CMake/Ninja 是构建工具，应与运行时依赖分开
记录；仅在真正的目标平台构建和运行测试后，才能宣称该平台工具链通过验证。
