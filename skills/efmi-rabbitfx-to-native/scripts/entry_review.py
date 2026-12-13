"""Read-only comparisons. Never select or follow a manifest path here."""

from collections import defaultdict
import posixpath


def declared(raw, parts=None):
    fields = defaultdict(list)
    claimed = set()
    errors = []
    try:
        lines = raw.decode("utf-8-sig").splitlines()
    except UnicodeDecodeError:
        return {}, set(), ["encoding"]
    for n, line in enumerate(lines, 1):
        code = line.partition(";")[0].strip()
        if not code:
            continue
        key, _, value = code.partition("=")
        key, value = key.strip().lower(), value.strip()
        if key == "part":
            name = posixpath.normpath(value.replace("\\", "/"))
            if not fields["entry"] or ":" in value or name.startswith(("/", "../")) or not name.lower().endswith(".efpart"):
                errors.append(f"invalid-part:{n}")
            elif name.casefold() in claimed:
                errors.append(f"duplicate-part:{n}")
            else:
                claimed.add(name.casefold())
                if parts is not None:
                    parts.append({"entry": fields["entry"][-1], "file": name})
            continue
        if not value or key not in ("version", "requires", "entry"):
            errors.append(f"field:{n}")
        else:
            fields[key].append(value)
    if fields["version"] != ["1"]:
        errors.append("version")
    caps = [cap.strip().lower() for row in fields["requires"] for cap in row.split(",")]
    if len(fields["requires"]) != 1 or "base-textures" not in caps or "" in caps or len(caps) != len(set(caps)):
        errors.append("requires")
    if claimed and "entry-parts" not in caps:
        errors.append("missing-entry-parts")
    entries = {}
    for path in fields["entry"]:
        name = posixpath.normpath(path.replace("\\", "/"))
        key = name.lower()
        if name.startswith(("/", "../")) or ":" in path or not key.endswith(".ini"):
            errors.append("invalid-entry")
        elif key in entries:
            errors.append("duplicate-entry")
        else:
            entries[key] = name
    if not entries:
        errors.append("no-entries")
    return entries, set(caps), errors


def compare_entries(mod, sources, requires):
    """Check declarations separately from script bytes and VM compilation."""
    expected = {s["entry"].lower(): s for s in sources if "entry" in s}
    files = {p.lower(): p for p in mod.native if p.lower().endswith(".efvk")}
    present = mod.manifest is not None
    parts = []
    entries, caps, errors = declared(mod.manifest, parts) if present else ({}, set(), [])
    listed = {k[:-4] + ".efvk": v for k, v in entries.items()}
    shared = [s for k, s in expected.items() if k in entries]
    diff = {
        "unlisted": sorted(s["entry"] for k, s in expected.items() if k not in entries),
        "additional_entries": sorted(v for k, v in entries.items() if k not in expected),
        "missing_or_excluded": sorted(v for k, v in listed.items() if k not in files),
        "unused_native": sorted(v for k, v in files.items() if k not in listed),
        "different_bytes": sorted(s["entry"] for s in shared if s.get("matches_native") is False),
        "missing_requires": sorted(set(requires) - caps) if present else [],
        "additional_requires": sorted(caps - set(requires)),
        "outside_target": sorted(caps - mod.capabilities),
        "declaration_errors": errors,
    }
    # The generator does not own hand-partitioned packages. Inventory the
    # files without following paths from the manifest or proposing a merge.
    if parts:
        known = {name.casefold() for name in mod.native}
        diff["entry_parts"] = parts
        diff["missing_parts"] = [p["file"] for p in parts if p["file"].casefold() not in known]
        multi = {posixpath.normpath(p["entry"].replace("\\", "/")).lower() for p in parts}
        shared = [s for s in shared if s["entry"].lower() not in multi]
    return {
        "status": "no-manifest" if not present else "differs" if any(diff.values()) else "matches-preview",
        "listed_byte_matches": sum(bool(s.get("matches_native")) for s in shared),
        **diff,
    }


def discard_inputs(references, draws):
    """Count original input sites, not a scope restoring its saved map."""
    sites = defaultdict(set)
    for draw in draws:
        for source in draw["active"].get("discard", ()):
            sites[source].add((draw["file"], draw["line"]))
    return [{"id": event["id"], "value": event["value"], "mapped": "preview" in event,
             "candidate_draw_sites": len(sites[event["id"]])}
            for event, *_ in references if event.get("field") == "discard"
            and "scope_op" not in event and event["value"].lower() != "null"]
