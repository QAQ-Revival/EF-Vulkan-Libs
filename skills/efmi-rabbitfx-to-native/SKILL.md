---
name: efmi-rabbitfx-to-native
description: 为终末地单个 EFMI Mod 只读扫描 RabbitFX 依赖，按绘制核对材质并生成 EF-Vulkan-Libs 原生材质的独立迁移预览。用于兼容性评估、缺失能力定位和迁移前对照，不负责激活、批量转库或修改共享 RabbitFX。
---

# EFMI RabbitFX 转原生材质

选择一个 Mod 的根目录，包含同一套换装、菜单和材质脚本。不要把整个 Mods 库当作输入。将脚本路径相对本技能目录解析，用 Python 3.12 或以上版本运行，无第三方依赖。

```sh
python -B scripts/preview.py "<单个 Mod 目录>"
python -B scripts/preview.py "<单个 Mod 目录>" --runtime 85 --output "<独立预览目录>"
python -B scripts/preview.py "<单个 Mod 目录>" --runtime 85 --capabilities base-textures,glow,cutout,rain --output "<另一独立目录>"
```

省略 `--output` 时只向标准输出打印 UTF-8 JSON 报告。预览目录放在源目录及 Mods 树外，选新目录或空目录。重复执行且内容相同时不重写。有差异时另选目录。不要改动原包、复制私人素材到交付物、把预览清单改成生效文件或切换后端。

## 选择目标

- 默认 `.84` 含 `base-textures,glow`。独立清理、FXMap 和 RainMap 均保留原行。
- `--runtime 85` 默认增加 `cutout`。`--capabilities` 指定完整能力集合，须包含 `base-textures`。只有显式列出 `rain` 才预览非空 RainMap。雨水只能确认部分采样，仍需雨天实测。
- 同名 `.vkini` 优先于 `.ini`。显式 include 相对引用文件解析。检查 `skipped` 和 `issues`，尤其是跳出 Mod 的 include、已有原生清单和隐式命名空间变化。禁用、隐藏及链接目录不展开。

## 核对预览

1. 从 `report.json` 查看 `summary`、实际生成的 `entries`、声明的 `requires` 及每个来源的哈希、预览路径和改动数。按 `issues` 定位文件、段落、行、原文和能力。区分保留的引用行数和全部诊断数，后者还包含固定槽、ShaderRegex 等风险。按原相对路径对照 `.efvk`。仅有未支持引用的脚本可原样输出供对照，不列为替代入口。`ef-vulkan.mod.preview` 不生效，目录未复制贴图和共享脚本。
2. 用 `events.json` 的 `sections` 和 `bindings` 追查资源声明、池、别名、条件、参数、调用顺序及 pre/post。检查 QAQM 持久化桥、按键、颜色表达式、换装分支、LOD 和回调。保留未能等价处理的取值、保存恢复、隐式复制及自定义脚本。
3. `draws.json` 按调用路径列出静态绘制记录。`explicit` 对应绘制指令，`caller-candidate` 是在 post 恢复前可能沿用游戏原绘制的入口。两类分别统计为 `draw_sites`（显式指令去重）与 `caller_candidates`。`via`、`active`、`pending` 和 `last` 的文件及行号对应事件 `id`。`conditions` 为本文件的条件行号。`default` 表示某条路径没有设置该值。遇到分支时按字段合并候选，不能据此认定某种组合实际出现。外部 Core、运行时别名、固定槽及着色器不执行。独立回调从空状态起算，未覆盖的路径需另查。记录描述原脚本，遇到 `legacy` 事件时仍须保留旧实现。
4. 核对 `SetTextures` 只提交基础贴图和 RainMap，`Run` 提交发光、调色及 FXMap。每次提交后重置该组待提交值。`.85` 的 `Clean` 与 `CleanTextures` 分别只清已应用的效果与基础贴图。常量 `null` 无须声明相应的 `.85` 贴图能力。DiscardMap 不能用 FXMap 的 `cutout` 代替。

汇报目标版本、显式能力、扫描和保留行数、主要阻塞位置及待实测项。`legacy-required` 表示仍需完整旧路径。`needs-validation` 只表示有候选替代入口。`no-references` 表示本次范围未识别到依赖。成功退出只说明扫描完成。后续验证应覆盖独立加载与旧角色同屏、连续绘制、换装及菜单、持久化和 F10 重载、主画面与阴影和雨天效果。
