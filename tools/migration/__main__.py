"""Review one Mod. Changes require an explicit action and external journal directory."""

import argparse
import json
from pathlib import Path

from .transaction import Transaction


def main(argv=None):
    cli = argparse.ArgumentParser(description="核对单个 Mod 的独立预览。默认只读，不批量处理。")
    cli.add_argument("mod", type=Path, help="单个 Mod 根目录")
    cli.add_argument("--preview", type=Path, help="含 report.json 的独立预览目录")
    cli.add_argument("--scripts", type=Path, help="可信的 efmi-rabbitfx-to-native/scripts 目录")
    cli.add_argument("--state", type=Path, help="同卷、Mods 树外的专用事务目录")
    group = cli.add_mutually_exclusive_group()
    for action, help_text in (("apply", "安装已核对且尚不存在的入口"), ("undo", "撤销该 Mod 上次安装"),
                              ("status", "只读核对事务记录"), ("recover", "恢复到中断前的状态")):
        group.add_argument("--" + action, dest="action", action="store_const", const=action, help=help_text)
    cli.set_defaults(action="plan")
    args = cli.parse_args(argv)
    needs_preview = args.action in ("plan", "apply")
    if needs_preview and not args.preview:
        cli.error("核对或安装必须指定 --preview。")
    if args.action != "plan" and not args.state:
        cli.error("此操作必须指定 --state。")
    try:
        tx = Transaction(args.mod, state=args.state, scripts=args.scripts)
        action = getattr(tx, args.action)
        result = action(args.preview) if needs_preview else action()
    except (OSError, ValueError, KeyError, TypeError, ImportError) as exc:
        cli.error(str(exc))
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
