# 单 Mod 原生入口事务

默认只读。支持 Python 3.12 以上版本和 `efmi-rabbitfx-to-native/2` 独立预览。只选择一个 Mod，保留原来的 INI、VKINI、素材、配置和预设。事务库只依赖标准库。核对和安装需要通过 `--scripts` 显式指定可信外部预览器的实际脚本目录。若技能入口是符号链接，请解析后使用实体目录。状态查询、恢复和撤销不加载预览器。

## 独立使用

可以从本目录运行 `python -m pip install .` 安装包。源码树内可以用 `python -B -m tools.migration` 代替 `efvk-migrate`。通过 Python 调用时从已安装包 `efvk_migration` 或源码 `tools.migration` 导入 `Transaction`。

以下示例使用隔离副本。将 `$mod` 指向单个 Mod，`$preview` 指向配套的完整独立预览目录，`$scripts` 指向可信的 `efmi-rabbitfx-to-native/scripts`。事务目录 `$state` 要和 Mod 同卷，放在 Mods 树外，并与预览、脚本目录分开。每次使用同一个事务目录。

```powershell
efvk-migrate $mod --preview $preview --scripts $scripts
efvk-migrate $mod --preview $preview --scripts $scripts --state $state --apply
efvk-migrate $mod --state $state --status
efvk-migrate $mod --state $state --undo
```

第一条命令只预览。核对 `files` 的来源、目标和所有权，查看原报告中的 `issues`。有核验提醒时仍要检查实机表现。未声明写入动作时不生成事务记录。

## 核对与回退

- 用原报告的版本和能力在内存中重新生成完整报告和产物，核对报告字节、所有输出摘要、来源与入口映射。拒绝未解决的依赖和修改过的预览。安装前再次核对所选 Mod 的脚本、相关 Core 和形变输入。
- 安装只新增缺少的 `.efvk`，最后发布 `ef-vulkan.mod`。清单移除预览首行说明。已有同内容文件沿用，已有整套匹配入口及其清单注释原样保留，均不取得所有权。存在内容冲突或生效清单缺件时停止。
- 同一份预览重复安装、安装后重新导出匹配报告再运行均不改写入口。新结果若和现有入口不同，先撤销原事务，再重新预览。未通过本库安装的入口始终由用户管理。
- 撤销不需要预览器和原报告。先核对文件身份与内容，再撤下清单，逆序移走本次新增入口。后续用户改动或同内容替换会阻止撤销。原脚本和持久状态后来发生的变化直接保留。
- 操作异常会尝试自动回退。进程中断后若状态为 `installing` 或 `removing`，使用 `efvk-migrate $mod --state $state --recover` 恢复到本次操作之前。若遇到手改冲突，保留事务目录和现有文件供核对。
- 同一事务目录内按 Mod 路径分开记录和加锁。操作期间请勿同时编辑或加载该副本。多文件操作依靠清单顺序和恢复记录，无法保证整个目录原子切换。校验摘要用于发现变更，事务目录和预览器须来自可信位置。
