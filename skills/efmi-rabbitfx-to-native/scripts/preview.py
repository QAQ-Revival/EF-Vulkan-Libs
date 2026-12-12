"""Scan a single legacy EFMI Mod and optionally write an inactive preview."""

import argparse
from collections import Counter
from pathlib import Path
import sys

from entry_review import compare_entries, discard_inputs
from legacy import LegacyMod, disabled
from migration import Migration
from preview_output import digest, seal, serialize, write_preview
from proportions import review_proportions
from shape_review import review_shapes, verify_shapes
from trace_draws import call_graph, trace_draws

CAPABILITIES = ("base-textures", "glow", "cutout", "rain", "material-state", "active-material", "discard",
                "shape-keys", "proportions")
SUPPORTED = {84: CAPABILITIES[:2], 85: CAPABILITIES[:4], 86: CAPABILITIES[:5], 88: CAPABILITIES[:7],
             104: CAPABILITIES[:8], 106: CAPABILITIES}
DEFAULTS = {v: tuple(c for c in caps if c not in ("rain", "discard", "shape-keys", "proportions"))
            for v, caps in SUPPORTED.items()}


class Preview(LegacyMod):
    def __init__(self, root, runtime, capabilities):
        super().__init__(root)
        self.runtime = runtime
        self.capabilities = set(capabilities).intersection(SUPPORTED[runtime])
        self.core = None
        self.core_proofs = {}
        self.shape_files = {}

    def scan(self):
        for path in sorted(self.discover(self.root)):
            self.read(path)
        calls = call_graph(self.blocks)
        migration = Migration(self)
        migration.render(calls)
        shapes = review_shapes(self, migration)
        proportions = None
        if "proportions" in self.capabilities:
            proportions = review_proportions(self, migration)
            # Both preview.write and the single-Mod transaction recheck these
            # dependencies. Keep the two reports' input maps separate.
            self.shape_files = self.shape_files | proportions["inputs"]
        self.files = migration.files
        draws = trace_draws(self.blocks, calls, self.issue)
        sources = sorted(self.sources.values(), key=lambda m: m["file"].lower())
        entries = [s["entry"] for s in sources if "entry" in s]
        requires = [f for f in CAPABILITIES if f in migration.requires]
        manifest = ["; Inactive preview. Keep the complete legacy package.", "version = 1",
                    "requires = " + ", ".join(requires), *("entry = " + name for name in entries)]
        self.files["ef-vulkan.mod.preview"] = ("\n".join(manifest) + "\n").encode()
        self.issues.sort(key=lambda i: (i["file"].lower(), i["line"], i["reason"]))
        blocked = sum(i["level"] == "blocked" for i in self.issues)
        mapped = sum(s.get("mapped", 0) for s in sources)
        counts = Counter(e.get("field", e["op"]) for e, *_ in self.references)
        native = {name.lower(): sha for name, sha in self.native.items()}
        for meta in sources:
            path = meta.get("preview")
            if path and path.lower() in native:
                meta["matches_native"] = native[path.lower()] == digest(self.files[path])
        report = {
            "runtime": self.runtime, "capabilities": [f for f in CAPABILITIES if f in self.capabilities],
            "status": "legacy-required" if blocked else "needs-validation" if entries else "no-references",
            "summary": {
                "files": len(sources), "references": len(self.references), "mapped": mapped,
                "retained": len(self.references) - mapped, "blocked": blocked,
                "verify": len(self.issues) - blocked, "draws": len(draws),
                "draw_sites": len({(d["file"], d["line"]) for d in draws if d["kind"] == "explicit"}),
                "caller_candidates": sum(d["kind"] == "caller-candidate" for d in draws),
                "edited_lines": sum(s.get("edits", 0) for s in sources),
                "active_evidence": dict(sorted(Counter(
                    e["evidence"] for rows in self.blocks.values() for e in rows
                    if "evidence" in e and "preview" in e).items())),
                "scopes": len(migration.scopes), "scope_pairs": sum(s["pairs"] for s in migration.scopes),
                "keys": self.keys, "operations": dict(sorted(counts.items())),
            },
            "requires": requires, "entries": entries, "bridges": sorted(self.bridges),
            "scopes": migration.scopes, "issues": self.issues, "includes": self.includes,
            "skipped": self.skipped, "sources": sources, "existing_native": self.native,
            "entry_review": compare_entries(self, sources, requires),
            "discard_inputs": discard_inputs(self.references, draws),
            "core_proofs": self.core_proofs,
            "shape_review": shapes,
        }
        if proportions is not None:
            report["proportions_review"] = proportions
        self.files["events.json"] = serialize({"sections": self.blocks, "bindings": self.bindings})
        self.files["draws.json"] = serialize(draws)
        seal(report, self.files, self.root)
        return report

    def write(self, output):
        verify_shapes(self)
        write_preview(self, output)


def main():
    parser = argparse.ArgumentParser(description="只读扫描单个 EFMI Mod，按需生成不生效的原生材质预览。")
    parser.add_argument("mod", type=Path, help="单个 Mod 目录")
    parser.add_argument("--output", type=Path, help="独立预览目录，省略时只打印报告")
    parser.add_argument("--runtime", type=int, choices=sorted(DEFAULTS), default=84, help="目标版本，默认 84")
    parser.add_argument("--capabilities", help="完整能力集合，形变与比例需显式选择。例如 " + ",".join(CAPABILITIES))
    args = parser.parse_args()
    caps = set(DEFAULTS[args.runtime])
    if args.capabilities is not None:
        caps = {c.strip().lower() for c in args.capabilities.split(",")}
        if "base-textures" not in caps or not caps.issubset(SUPPORTED[args.runtime]):
            parser.error("须含 base-textures。cutout、rain 从 .85 起，material-state 从 .86 起，"
                         "active-material、discard 需要 .88，shape-keys 需要 .104，proportions 需要 .106。")
    if not args.mod.is_dir() or disabled(args.mod.absolute()) or args.mod.resolve().name.lower() == "mods":
        parser.error("请选择单个已启用的 Mod 目录。")
    preview = Preview(args.mod.resolve(), args.runtime, caps)
    try:
        preview.scan()
        if args.output:
            preview.write(args.output)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    sys.stdout.buffer.write(preview.files["report.json"])


if __name__ == "__main__":
    main()
