<p>
  <img width="210" height="210" src="https://raw.githubusercontent.com/Qv2ray/Qv2ray/master/assets/icons/qv2ray.png" alt="Qv2ray"/>
  </br>
  <h1>Qv2ray - Unleash Your Xray</h1>
  基于 Qt 6 的跨平台 Xray / V2Ray-core v5 客户端，目标平台为 Windows、Linux 与 macOS
  </br>
  插件接口已迁移至 QvPlugin-Interface v5
</p>

> **当前状态：** 主线最低要求 **Qt 6.8**。Windows x64 已完成 Qt 6.12.1 + vcpkg
> 的本地构建、18 项 CTest 与 GUI 启动验证；Debian 13 (trixie) 已使用系统 Qt 6.8.2
> 完成配置、构建、20/20 项 CTest、`dpkg-buildpackage` 打包、lintian 零标签校验（含
> pedantic）、AppStream/desktop 校验以及无界面冒烟启动（加载两个内置 v5 插件）。
> 构建矩阵与 Windows 安装包仍固定 Qt 6.12.1，Debian 打包使用目标发行版的系统 Qt；
> 本轮修改后的 Windows 重新构建、macOS、Debian unstable 与云上打包未在本次本地验证中运行。

## 核心支持

默认使用 [Xray-core](https://github.com/XTLS/xray-core)，可选使用
[v2fly/v2ray-core](https://github.com/v2fly/v2ray-core) 的 V2Ray-core v5。
**V2Ray-core v4 支持已移除**：旧枚举、启动与校验分支、界面选项及打包项均已删除。

- 新配置默认核心路径为 `core/xray`（Windows 为 `core/xray/xray.exe`），核心实现为 **Xray-core**。
- 在「首选项 → 内核设置 → Core Implementation」中可以在 Xray-core 和 V2Ray-core v5 (v2fly)
  之间切换。
- 配置校验、版本探测和启动会按所选核心自动使用正确的命令行参数。
  Xray-core 使用 `--version`、`run -c <config>` 和 `run -test -c <config>`；
  v2fly v5 使用 `version`、`run -c <config>` 和 `test -c <config>`。
- 旧配置升级时会根据已配置的核心文件名推断并保留 Xray 或 v2fly v5，不会把已有的
  `v2ray` 配置当作 Xray，也不会把 `xray` 配置当作 v2fly。
- 配置中遗留的 v4 选择值会迁移为 Xray-core 并写回；误把 v4 可执行文件当作 v5
  选择时，校验会报告版本不匹配并拒绝启动。配置格式仍为版本 15，详见
  [核心支持与配置迁移](docs/core-support.md)。

### 核心与 GEO 资源从哪里来

| 获取方式 | Xray-core | V2Ray-core v5 |
| --- | --- | --- |
| Windows 便携包 | 内置 `v26.11.9`，位于 `core/xray/xray.exe` | 内置 `v5.53.0`，位于 `core/v2ray-v5/v2ray.exe` |
| Linux 通用便携包（AppImage / tar.zst） | 内置 `v26.11.9`，位于 `usr/share/qv2ray/core/xray/xray` | 内置 `v5.53.0`，位于 `usr/share/qv2ray/core/v2ray-v5/v2ray` |
| 普通源码构建、Debian 包及其他平台 | 用户自行提供 Xray 可执行文件及 GEO 数据 | 用户自行提供 v5 可执行文件及 GEO 数据 |

Windows 便携包中的两个核心均由 [cores.json](packaging/windows/cores.json) 锁定版本、下载地址与
SHA-256，并各自带有匹配的 `geoip.dat`、`geosite.dat`；打包说明见
[Windows 便携包](packaging/windows/README.md)。Linux 通用包的 Xray/v2fly 版本和 SHA-256、Qt 依赖与打包工具由
[packaging/linux/dependencies.json](packaging/linux/dependencies.json) 锁定；AppImage 与 tar.zst 使用同一份运行时与核心，
由 [Linux 通用便携包](packaging/linux/README.md) 说明产物、运行方法与基线限制。普通构建不会下载或捆绑核心，默认在配置目录的
`vcore/` 下查找；具体布局、自定义路径和校验规则见 [docs/core-support.md](docs/core-support.md)。

## 依赖与构建

| 层次 | 当前基线 |
| --- | --- |
| UI 与构建 | Qt 6.8 最低（构建矩阵、Windows 安装包与 Linux 通用包固定 6.12.1；Debian 打包使用系统 Qt：trixie 6.8.2 / unstable 6.11.2）、CMake 3.28+（矩阵固定 4.5.1）、Ninja 1.13.2（矩阵）、Python 3.12；Qt 5 分支已删除 |
| Windows 原生运行时 | vcpkg manifest：OpenSSL 4.1.1、cURL 8.24.0、gRPC 1.86.1、Protobuf 7.37.0 等 |
| 随源码保存的组件 | libuv 1.53.0、uvw 3.4.0、semver-utils 2.0.0、libqrencode 4.1.1、SingleApplication 3.5.6 |
| 插件接口 | QvPlugin-Interface v5；宿主与内置协议/订阅插件已适配，旧 v3 二进制插件须重新编译 |

旧的依赖下载脚本、`libs/deps`、`libs/tools`、`libs/x64-windows`、`libs/Qt` 预构建目录及
`v2ray-v4` 打包项均已删除。Windows 依赖只由 manifest/overlay 或显式配置的依赖前缀提供，
不再回退到仓库中的预编译库。完整版本、提交、许可证和验证环境以
[SECURITY.md](SECURITY.md)、[依赖升级评估](docs/dependency-upgrade-evaluation.md) 和
[CycloneDX SBOM](sbom.cdx.json) 为准。

在已加载 Visual Studio 2022 环境的 PowerShell 中，配置、构建、测试和安装的入口为：

```powershell
cmake --preset release `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows `
  -DCMAKE_PREFIX_PATH=C:/Qt/6.12.1/msvc2022_64
cmake --build --preset release --parallel
ctest --preset release --output-on-failure
cmake --install --preset release
```

工具会读取 [vcpkg.json](vcpkg.json)、[vcpkg-configuration.json](vcpkg-configuration.json)、
[CMakePresets.json](CMakePresets.json) 和 [packaging/](packaging) 中的 overlay/triplet。
Windows 测试需把 Qt 与 vcpkg 的 `bin` 加入 `PATH`，并建议设置短路径 `TEMP`/`TMP`；
完整步骤、依赖版本来源、SBOM 生成和故障说明见 [构建工具链与依赖供给](docs/build-toolchain.md)。

Linux 使用发行版提供的 Qt 6.8+ 与系统依赖；在 Debian 13 (trixie) 上可直接配置、构建并测试：

```sh
cmake --preset release
cmake --build --preset release --parallel
ctest --preset release --output-on-failure
```

构建矩阵在 Ubuntu 22.04 上用 Qt 6.12.1 生成自带 Qt/OpenSSL、gRPC/Protobuf 与两个官方核心的
Linux x64 AppImage 与 tar.zst，供没有发行版 Qt 6.8 的现代发行版使用；基线是 glibc 2.35，
宿主仍需提供 OpenGL/EGL、X11/xcb、fontconfig/freetype 等标准图形运行库与显示服务，不等于支持
所有历史发行版或 ARM。使用 `dpkg-buildpackage -us -uc -b` 可生成
面向目标发行版的 `.deb`；构建依赖、`lintian` 与打包细节见
[构建工具链与依赖供给](docs/build-toolchain.md)。

Windows 便携包由 `node packaging/windows/package-portable.mjs` 生成；安装包使用 CMake/CPack
与 NSIS 构建。SBOM 可用标准库脚本重新生成并校验：

```powershell
python tools/security/dependency_audit.py sbom
python tools/security/dependency_audit.py check-sbom
```

## 文档

- [核心支持与配置迁移](docs/core-support.md)：Xray / v2fly v5 的差异、核心校验和旧配置行为。
- [构建工具链与依赖供给](docs/build-toolchain.md)：Qt 6、vcpkg、固定工具链、测试与 SBOM。
- [依赖升级评估](docs/dependency-upgrade-evaluation.md)：Qt 6、uvw/libuv、QJsonStruct 与插件接口迁移记录。
- [安全与依赖清单](SECURITY.md)：当前锁定版本、来源、历史审计基线和更新流程。
- [Windows 便携包](packaging/windows/README.md)：核心捆绑路径、更新方式及打包流程。
- [Linux 通用便携包](packaging/linux/README.md)：AppImage/tar.zst 产物、运行方式、核心默认值与打包工具更新。

---

## CI 状态

[![Qv2ray Debian packages](https://github.com/Qv2ray/Qv2ray/actions/workflows/deb.yml/badge.svg)](https://github.com/Qv2ray/Qv2ray/actions/workflows/deb.yml)
[![Qv2ray Windows Installer](https://github.com/Qv2ray/Qv2ray/actions/workflows/nsis.yml/badge.svg)](https://github.com/Qv2ray/Qv2ray/actions/workflows/nsis.yml)
[![Qv2ray build matrix - cmake](https://github.com/Qv2ray/Qv2ray/actions/workflows/build-qv2ray-cmake.yml/badge.svg)](https://github.com/Qv2ray/Qv2ray/actions/workflows/build-qv2ray-cmake.yml)
[![Qv2ray security - SCA and SBOM](https://github.com/Qv2ray/Qv2ray/actions/workflows/security.yml/badge.svg)](https://github.com/Qv2ray/Qv2ray/actions/workflows/security.yml)

构建矩阵与 Windows 安装包工作流固定 Qt 6.12.1；Debian 打包工作流在 Debian trixie /
unstable 容器中直接使用发行版的 Qt（6.8.2 / 6.11.2）。徽章反映远端 CI 状态，不代表
这些平台已在本次本地验证中通过。

Translation Platform: **[Crowdin](https://crowdin.com/project/qv2ray)**

## Special Thanks

**[JetBrains Developer Toolbox](https://www.jetbrains.com/?from=Qv2ray)**

---

## Licences

This is free software, and you are welcome to redistribute it under certain conditions.

### Third-party Libraries and Resources

See: [assets/credit.html](assets/credit.html)

Qv2ray is licenced under [![License: GPL v3](https://img.shields.io/badge/License-GPL%20v3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)

```
    Qv2ray, a Qt frontend for V2Ray and Xray. Written in C++

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <https://www.gnu.org/licenses/>.
```

## Star History

![stars](https://starchart.cc/Qv2ray/Qv2ray.svg)
