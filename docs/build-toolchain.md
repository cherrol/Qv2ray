# 构建工具链与依赖供给

本文记录 Qv2ray 主线的可复现构建入口。发布产物中的依赖版本与许可证仍以
[`sbom.cdx.json`](../sbom.cdx.json) 和 [`SECURITY.md`](../SECURITY.md) 为准。

## 基础要求

- CMake **3.28 或更新版本**，使用 `CMakePresets.json`（schema v6）。
- Ninja。CI 固定使用 CMake 4.5.1 与 Ninja 1.13.2，由 Python 3.12 的 `cmake`、
  `ninja` wheel 安装，Ubuntu、macOS 和 Windows 共用同一版本。
- 支持 C++17 的编译器。Windows 使用 VS 2022 v143（MSVC 14.4x）与 vcpkg
  manifest；Qt 使用 **6.12.1**（最低要求 Qt 6.12），路径由
  `CMAKE_PREFIX_PATH` / `Qt6_DIR` 指定。主线只支持 Qt 6；`QV2RAY_QT6=OFF`
  会直接报错，不再保留 Qt 5 构建分支。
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
Windows x64 已使用 Qt 6.12.1、VS 2022、CMake 4.5.1、Ninja 1.13.2 完成全新配置、
构建与安装；18 个 CTest 全部通过，并实际启动 GUI 验证两个内置 v5 插件已加载。
移除 V2Ray-core v4 与旧 `libs/` 预构建依赖后，又在同一 Windows x64 环境完成增量构建、
安装与测试，18 个 CTest 仍全部通过；便携包与 NSIS 安装包均已重新生成。便携包现有
107 个归档条目（含可执行文件及 GEO 数据），只含 Xray-core 与 V2Ray-core v5。
Linux/macOS 构建矩阵与 Windows 便携/安装包工作流已按 Qt 6.12.1 和新版打包流程更新；
旧发行版容器无法提供 Qt 6.12.1，因此自动 DEB 工作流已停用。Linux、macOS 与云上打包
未在本地 Windows 验证中运行，不能把本文的实测结论外推到这些平台。

Windows 原生运行时（OpenSSL、cURL、gRPC、Protobuf 及其传递依赖）由
[`vcpkg.json`](../vcpkg.json) 与 [`vcpkg-configuration.json`](../vcpkg-configuration.json)
管理，基线锁定在 `128b6e2fda15c95abecae4d5185bdb97510e2903`。vcpkg 使用
`packaging/vcpkg-triplets/x64-windows.cmake`（VS 2022 v143、动态 CRT、动态库）
和 `packaging/vcpkg-overlay/` 中的 OpenSSL 4.1.1、gRPC 1.86.1、re2 兼容补丁。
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
`sbom.cdx.json` 并在干净目录重建。Linux、macOS 仍使用各自系统包管理器，不需要
vcpkg toolchain。仓库不再包含 `libs/deps`、`libs/tools`、`libs/x64-windows`、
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

## 依赖版本的单一事实来源

| 层次 | 来源 | 约束 |
| --- | --- | --- |
| Git 子模块 | `.gitmodules` 与各子模块 gitlink | 新版迁移应固定到明确提交或发行标签 |
| 源码快照 | `3rdparty/*/UPSTREAM.md`、`tools/security/dependency-pins.json` | 记录上游 URL、版本、提交及许可证 |
| Qt 6 扩展与兼容补丁 | `3rdparty/QJsonStruct`（`dev` d9970466）、`src/plugin-interface`（`interface-v5` f576dcd7） | 随父仓库 vendored（并登记于 `tools/security/dependency-pins.json`）；QJsonStruct 兼容层、v5 宿主/内置插件及本地 ABI 适配随树保存，不能当作纯上游版本 |
| Windows 原生运行时 | `vcpkg.json`、`vcpkg-configuration.json`、`packaging/vcpkg-overlay/` | manifest 基线 + overlay；版本写入依赖 pins 与 SBOM |
| Windows 便携包核心 | `packaging/windows/cores.json` | 锁定 Xray-core / V2Ray-core v5 的版本、下载 URL、SHA-256 与归档内路径；脚本据此生成 SBOM |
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
