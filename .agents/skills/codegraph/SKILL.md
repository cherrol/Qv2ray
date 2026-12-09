---
name: codegraph
description: 用本机 codegraph-rust（CodeGraph 0.1.0）查 Qv2ray 的 C++/Qt 代码结构与架构：语义检索、依赖/调用链、影响面、架构与复杂度分析；含索引机制、provider 配置、沙箱 HF 缓存、单进程约束与"不能当验收证据"的边界。
---

# CodeGraph（codegraph-rust）

CodeGraph 是本机自建的**外部**代码认知工具（Rust + 内嵌 SurrealDB），把本仓库的 C++ 代码变成带嵌入向量的知识图，并内置一个用 LLM 推理的 agentic 层。**它不是本项目 CLI，也不是验收依据**：构建、测试与发布仍以 [CMakeLists.txt](../../../CMakeLists.txt)、CI 与 `README.md` 为准。

## 现状

| 项 | 值 |
|---|---|
| 二进制 | `~/.local/bin/codegraph`（0.1.0，本地构建，107 MB） |
| 源码 | [Jakedismo/codegraph-rust](https://github.com/Jakedismo/codegraph-rust) `75439a1`，`cargo install --all-features` |
| 索引库 | `.codegraph/db`（SurrealKV，已 gitignore，可随删随建） |
| 语言 | tree-sitter C++（`-l cpp`）；本仓库只有 `src/**`、`test/**`、`3rdparty/libsemver` 的 `.cpp/.hpp` 会被解析 |
| 嵌入 | 进程内 candle，`sentence-transformers/all-MiniLM-L6-v2`（384 维） |
| 配置 | 仓库根 `.codegraph.toml`（provider/模型/排除规则），机密在 `.env` |
| MCP | `.agents/mcp_config.json` 的 `codegraph` 条目；DSH 在「MCP 服务器配置」卡片里加 |

## 本机构建的两处补丁

上游 0.1.0 在本机环境有两个缺陷，已在源码树上改掉（改动留在 `ra3-maps-generator/.artifacts/tooling/codegraph-rust/`，不入库）：

1. `crates/codegraph-core/src/config_manager.rs`：嵌入 provider 校验加入 `"local"`。上游把 `local` 后端实现了却没放进白名单，`auto` 又不会回退到它，导致 "No embedding backend initialized"。
2. `crates/codegraph-vector/src/local_provider.rs`（两处）：`pooled.pow(&Tensor::new(2.0, ..))` 改为 `pooled.sqr()`。candle 的 `pow` 不做标量广播，索引时报 `pow failed: shape mismatch in mul`。

重新构建：

```bash
cd /home/cherrol/dev/ra3-maps-generator/.artifacts/tooling/codegraph-rust
cargo install --path crates/codegraph-mcp-server --bin codegraph --all-features --locked --force --root "$HOME/.local"
```

升级上游后这两处补丁会丢失，需重新套用或改用其它嵌入 provider。

## 嵌入模型与沙箱

- 模型已用 `curl` 预置在 `~/.cache/huggingface/hub/models--sentence-transformers--all-MiniLM-L6-v2/`（88 MB）。
- hf-hub 会往缓存写锁文件。**在 HOME 只读的 Agent 沙箱里**（本仓库的 DSH 会话默认如此），直接跑索引会报
  `Failed to download tokenizer: Read-only file system`。处理方式：

  ```bash
  mkdir -p .cache/hf
  cp -r ~/.cache/huggingface/hub/models--sentence-transformers--all-MiniLM-L6-v2 .cache/hf/hub/  # 只需一次
  HF_HOME="$PWD/.cache/hf" codegraph index . -l cpp --index-tier fast --force
  ```

  `.cache/` 已在 `.gitignore` 中；可写 HOME 的机器不用设置 `HF_HOME`。
- 备选 provider：`ollama` 需要可用的 ollama 服务（本机当前缺 `llama-server`，不可用）；`onnx` 需要 `codegraph-vector/onnx` 特性（本机构建未含）。`provider = "auto"` 在本版本不会回退到本地后端，必须显式 `local`。

## 命令

```bash
codegraph index . -l cpp --index-tier fast      # 重建索引（单进程，先停掉 MCP server）
codegraph db-check                              # 确认打开的库路径/可写性
codegraph config agent-status                   # 看 LLM provider、模型与 tier
codegraph estimate                              # 只估算节点/边与嵌入耗时，不写库
codegraph agent context "问题"                   # 不走 MCP 的 CLI 版 agentic 查询
codegraph start stdio --watch                    # MCP server（cwd 必须是仓库根）
codegraph stop                                   # 停掉后台 server
```

- `--index-tier fast` 只做 tree-sitter 解析，不需要编译数据库或编译成功；`balanced`/`full` 会尝试更重的符号解析，耗时显著增加。
- 扫描遵循 `.gitignore`，`.codegraph.toml` 的 `[daemon] exclude_patterns` 再兜一层（`build*/`、`out/`、`3rdparty/`、`libs/`、`.cache/`、`.aoci/`、`.codegraph/` 等）。
- 不在 PATH 上时用 `~/.local/bin/codegraph`。

## 什么时候用

- 语义定位："哪里处理订阅更新 / 连接生命周期 / 路由规则匹配"这类不确定在哪的问题。
- 改动影响面：谁调用某个类/函数、依赖链、耦合与热点。
- 架构概览：模块图、公开接口面。

## 什么时候不用

- **已知位置**：直接读文件更快。
- **数值与规格**：协议、配置格式、构建参数、翻译文本——走源码、`assets/`、CMake 与 CI。
- **验收**：CodeGraph 的结论只是线索，不能作为交付证据；编译与测试结果才是。

## 成本与约束

- agentic 工具（`agentic_context` / `agentic_impact` / `agentic_architecture` / `agentic_quality`）会调用 `.codegraph.toml` 里配置的 DeepSeek 端点（`.env` 的 `OPENAI_COMPATIBLE_API_KEY`），**每次调用都消耗 API token**；不需要时把 `[llm] enabled = false` 关掉，只用索引、向量检索与关系图。
- 同一个项目库**只能被一个进程打开**：MCP server/daemon 在跑时不要再 `codegraph index`；反之亦然。
- 索引是本机缓存，换机或大改后重建；`.codegraph.toml`、`.agents/mcp_config.json` 与 `.agents/skills/codegraph/` 入库，`.codegraph/` 与 `.env` 不入库。
