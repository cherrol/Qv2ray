# 节点配置恢复

配置目录内的 `connections.json`、`groups.json`、`routes.json` 和 `connections/*.qxray.json` 由同一套保存流程管理。
保存前，客户端会记录本次涉及文件的原始内容。记录保存在配置目录下的 `backups/` 中，包含订阅信息和节点凭据，
请按原配置相同的保密要求保存，避免上传到工单或公共仓库。

## 启动时发生错误

- `backups/pending.json` 表示上一次写入尚未完成。下次启动会先尝试回滚。请保留此文件。
- 索引无法解析、缺少配对索引或分组引用了不存在的节点 ID 时，客户端会提示出错的文件并停止加载。
- 节点索引中仍有记录、但已不属于任何分组的节点会出现在默认组中。客户端不会在启动时删除这些节点。
- 单个节点文件缺失时，索引仍会保留。可以从历史记录中恢复被本客户端改写或移除的文件。

## 在独立目录中恢复

退出 qxray 后，先将整个配置目录另存一份。以下命令在源码仓库根目录执行，使用 Python 3.10 或更高版本。
将示例中的 `PROFILE` 换成配置目录，将 `RECOVERED` 换成一个尚不存在、与原目录相互独立的新目录。

```sh
python -B tools/profile_recovery.py list PROFILE
python -B tools/profile_recovery.py restore PROFILE current RECOVERED
```

`current` 导出最后一次完整提交的状态。如需恢复到某次保存之前，将 `current` 换为列表中该次保存的完整
`undo-*.json` 文件名。每次导出使用不同的新目录。核对导出的节点、分组和路由，再在客户端关闭时用恢复的文件替换相应配置。

最近五次有实际变化的保存会各保留一份增量记录。更早的版本、从未保存过的文件和外部程序删除的未备份内容可能无法找回。
全局设置 `qxray.conf`、插件配置和日志不在此恢复范围内。Windows 安装程序另行创建的旧版配置备份存放在
`%LOCALAPPDATA%\qxray-upgrade-backups` 中。
