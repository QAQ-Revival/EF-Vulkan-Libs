"""Check relative highlight separation from paired, anonymous luminance bounds."""

from math import isfinite


def contrast(regions):
    """Enclose the brighter/dimmer ratio above a diffuse reference."""
    if not isinstance(regions, list) or len(regions) != 3:
        return None
    for bounds in regions:
        if not isinstance(bounds, list) or len(bounds) != 2:
            return None
        if not all(type(v) in (int, float) and 0 < v < float("inf") for v in bounds):
            return None
        if bounds[1] < bounds[0]:
            return None
    white, low, high = regions
    if min(low[0], high[0]) <= white[1] or high[1] < low[0]:
        return None
    try:
        ratios = high[0] / low[1], high[1] / low[0]
    except OverflowError:
        return None
    return ratios if all(isfinite(x) for x in ratios) else None


def evaluate(report, sample):
    if not report.get("signature") or any(report[k] != sample.get(k) for k in ("frame", "signature")):
        return "wrong-frame"
    routes = [p for p in report["paths"] if p["swap"] == sample.get("swap") and p["status"] == "probe"]
    if len(routes) != 1:
        return "no-reviewed-pair"
    pair = routes[0]["pair"]
    if any(sample.get(k) != pair[k] for k in ("consumer", "binding", "before", "after")):
        return "wrong-boundary"
    if not all(sample.get(k) is True for k in ("aligned", "linearised", "exposure_accounted", "unmixed")):
        return "insufficient-context"
    source, output = contrast(sample.get("input")), contrast(sample.get("output"))
    if source is None or output is None or source[0] <= 1:
        return "insufficient-signal"
    return "reduced-highlight-separation" if output[1] < source[0] else "no-resolved-reduction"
