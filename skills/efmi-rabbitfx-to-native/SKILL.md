---
name: efmi-rabbitfx-to-native
description: 为终末地单个 EFMI Mod 只读扫描 RabbitFX 依赖、完整位置形态键和身高头身比例，生成 EF-Vulkan-Libs 原生入口的独立迁移预览。用于兼容性评估、缺失能力定位、旧脚本改动后的原生入口对照，不负责激活、批量转库或修改共享 RabbitFX。
---

# EFMI RabbitFX 转原生材质

选择同一套换装、菜单和材质脚本所在的单个 Mod 根目录。用 Python 3.12 以上版本运行，脚本路径相对本技能目录，无第三方依赖。保留 DX11 的 `.ini`、桥接版的 `.vkini` 和所有共享素材。原生入口使用同一相对位置的 `.efvk`，清单条目沿用逻辑 `.ini` 名。

```sh
python -B scripts/preview.py "<单个 Mod 目录>"
python -B scripts/preview.py "<单个 Mod 目录>" --runtime 86 --output "<独立预览目录>"
python -B scripts/preview.py "<单个 Mod 目录>" --runtime 86 --capabilities base-textures,glow,cutout,rain,material-state --output "<独立预览目录>"
python -B scripts/preview.py "<单个 Mod 目录>" --runtime 88 --capabilities base-textures,glow,cutout,rain,material-state,active-material,discard --output "<独立预览目录>"
python -B scripts/preview.py "<单个 Mod 目录>" --runtime 104 --capabilities base-textures,glow,cutout,rain,material-state,active-material,discard,shape-keys --output "<独立预览目录>"
python -B scripts/preview.py "<单个 Mod 目录>" --runtime 106 --capabilities base-textures,glow,cutout,rain,material-state,active-material,discard,shape-keys,proportions --output "<独立预览目录>"
```

省略 `--output` 时只打印 UTF-8 JSON 报告。输出放在源目录及 Mods 树外。不要复制素材、激活预览清单、改动原包或切换后端。

## 选择目标和来源

清单使用 `entry-parts` 时，同一入口可以有多份按顺序加载的 `.efpart`。核对 `entry_review.entry_parts` 和 `missing_parts`。保留原有分文件和清单，不用单文件预览覆盖它们。

- 默认目标 `.84` 含 `base-textures,glow`。`.85` 增加 `cutout` 和分组清理。`.86` 和 `.87` 选 `--runtime 86`，支持 `material-state`。`.88` 增加 `active-material`。
- `--capabilities` 指定完整能力集合，须含 `base-textures`。非空 RainMap 和 DiscardMap 默认关闭。从 `.85` 可显式加入 `rain`，从 `.88` 可再加入 `discard`。只确认了部分雨水和 FaceShadow 采样，需分别实测雨天及面部阴影。
- 同名 `.vkini` 优先于 `.ini`。显式 include 相对引用文件解析。检查 `skipped` 和 `issues`，尤其是跳出 Mod 的 include、嵌套原生包和隐式命名空间变化。禁用、隐藏和链接目录不展开。
- 根目录已有原生入口时仍可独立预览旧脚本。先看 `entry_review`。没有清单时为 `no-manifest`。声明、能力与文件都符合预览时为 `matches-preview`。遇到 `differs` 时检查漏列入口、额外入口、缺失文件、能力差异及清单格式。仅有 `matches_native` 不能证明清单列出了对应入口。原生专属改动保留对照，工具不判断游戏实际选择的入口。
- 源脚本或目标版本变化后可在同一独立目录重跑。工具核对源文件与上次生成文件的哈希，更新有变化的输出，移除已失去来源的预览。源文件在扫描期间变化时重扫。若输出已有活动清单、手改文件、其他内容或无校验记录的旧版报告，保留该目录并另选新位置。

## 核对预览

### 可选的完整位置形态键

- `--runtime 104` 配合显式的 `shape-keys` 才会尝试合并连续的形变计算。默认维持原有调用。该模式会读取和核对涉及的位置缓冲区及 HLSL 文件，工作量随文件大小变化。
- 核对 `shape_review.groups` 中的基准、权重顺序、源文件行号、输出和 `writable_copy`。若后续衣物贴合、轮廓或法线处理还要修改 `cs-u5`，保留独立可写副本。保留其他脚本和共享文件。
- 只对已经核实计算内容、单一调用、完整调度、16 字节步长和一致顶点数的组生成 `shape`。见到 `shape-preserved` 或 `shape-unresolved` 时，查看原因和保留下来的依赖。不把稀疏形态键、动态分支或不明别名强行合并。

### 可选的身高与头部比例

- `.106` 起显式加入 `proportions`。与 `shape-keys` 独立，按需保留原有能力组合。只有通过核对并生成相应命令时才把能力写入清单。
- 核对 `proportions_review.helpers` 的调用结构、原分派位置、命令与条件。工具比对完整调用段、空间身份和帧龄选择、计算槽、展开相对 include 后的内核及位移场。核对 `inputs` 的文件摘要。预览和单包事务会在写入前复查这些依赖。
- `height` 只处理选中的 16 行实例配置。带姿态的 `head` 沿用原头骨行号和顶点范围，仅覆盖步长 16 或 40 字节且最多 4096 个顶点的已验证分支。短配置、无效姿态和其余范围保留原分派，所有旧着色器和素材仍须保留。
- 查看 `retained` 和 `proportions-preserved` 诊断。额外颈部修正、绑定空间变形、面部姿态记录及未经核实的调用保持原样。整份入口与已有原生脚本冲突时保留手改。若现有清单缺少新增比例入口，`entry_review` 会报告 `differs`，单包事务不会覆盖活动清单。

### 材质与入口

1. 从 `report.json` 查看 `summary`、`entries`、`requires`、来源哈希及路径。按 `issues` 定位文件、段落、行、原文和所需能力。引用行数和全部诊断数分别统计。对照 `.efvk` 时留意仅含未支持引用的文件可能原样输出，不列为替代入口。`ef-vulkan.mod.preview` 不生效。
2. 从 `events.json` 的 `sections` 和 `bindings` 追查条件、别名、资源池、参数、pre/post 和调用顺序。核对 QAQM 持久化桥、按键、菜单、换装、LOD 及重载。`SetTextures` 提交基础贴图与 RainMap，`Run` 提交发光、调色与 FXMap。每次提交后重置该组待提交值。`Clean` 和 `CleanTextures` 只清各自已应用的值。
3. `draws.json` 中 `explicit` 对应绘制指令，`caller-candidate` 对应 post 恢复前可能沿用游戏原绘制的入口。`via`、`active`、`pending`、`last` 的文件及行号对应事件 `id`。`conditions` 指本文件条件行号。`default` 表示某条路径未设值。分支按字段合并候选，实际组合仍待验证。独立回调从空状态起算。外部 Core、动态调用、固定槽和着色器的实际执行需另查。

## 核对 .86 材质状态

- `reads_pending` 和 `pending_sources` 标出待提交贴图的明确引用及材质参数表达式的读取来源。检查读取在相应提交之前。`.86` 对 DiscardMap 仅能映射常量 `null`。
- 用 `scopes` 核对快照起止位置、类型和调用次数。完整的 13 个固定槽及参数使用 `save-active/restore-active`，另含 7 张贴图和 5 个参数时使用 `save/restore`。前者保留区间内新写的待提交值。两类都保留普通游戏槽位、网格和常量缓冲区的原保存恢复逻辑。
- 仅转换私有、字段一一对应、调用位于同一绘制分支且嵌套闭合的快照。每组首行写入材质栈操作，合并行在事件中记为 `covered`，保留行号和注释。检查 `legacy` 行和配对诊断，勿按角色名删除未确认的槽位。
- 保存后紧接两组清理，且 7 张贴图和 5 个参数全部回到初始值时，`scopes[].clear` 给出合并成 `material = clear` 的位置。只有单独的清理命令时仍按组处理。
- `scopes[].wrappers` 列出经过包装命令配对的调用位置。工具追踪仅由包装段写入的零初始标志，未知条件两边都检查。跨 pre/post 时核对同一入口、同一分支和条件变量稳定性。调用方有别名、恢复次序不明或任一路径留下未关闭的状态时，保留旧实现。
- 若包装调用了外部 EFMIv1 命令，工具只在标准 Mods 布局下只读核对同级 `Core/EFMI` 的实现。`core_proofs` 列出核实过的纯标量辅助段和文件哈希。离线副本缺少所需 Core 或无法确认调用时，报告阻塞，不根据命令名称推断。

## 核对 .88 活动材质

- `material.main`、`material.shadow` 只替代绘制回调里与 RabbitFX 通道的明确相等比较。对照原有括号、其他条件及 `DRAW_TYPE`。
- `material.active.*` 只读写已应用的字段。核对 `effects_enabled`、`textures_enabled` 的独立开关，禁用时仍保留字段。保留原来从色相圈数转为度数的 `*360` 以及饱和度和明度的 `*100`。不要增加整组提交。
- 查阅 `summary.active_evidence` 和事件的 `evidence`、`reads_active`、`writes_active`。固定槽需有通道与启用位、私有保存恢复、或调色着色器输出与效果提交等关联证据。按字段迁移的局部快照保留原条件及临时变量，单独出现的游戏资源槽维持原样。
- DiscardMap 随基础贴图提交，FXMap 随效果提交。互不代换。缺少能力、引用来源不明或涉及非等价复制时，保留对应旧路径。
- `discard_inputs` 按原行列出非空的待提交 DiscardMap 输入，排除已合并的快照恢复。每行的 `candidate_draw_sites` 是静态候选位置数，不同分支可能指向同一绘制。贴图名含 Cutout 也要按赋值字段判断。FaceShadow 目前仅确认特定红通道采样，遇到图形只在 Alpha 变化的遮罩应单列待实测，勿自动换通道。

汇报目标版本、能力、映射和保留行数、阻塞位置及待实测项。`legacy-required` 表示仍需完整旧路径。`needs-validation` 只表示已有候选入口。`no-references` 表示扫描范围内未识别到依赖。后续核对独立加载、旧角色同屏、连续绘制、换装、菜单、持久化、F10 重载、主画面、阴影和雨天效果。
