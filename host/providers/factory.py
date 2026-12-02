"""Archon Factory + Attention Queue — the dial's mirror of two Archon console views.

Factory (a provider, `kind: "factory"`): the console's /console/factory map. A project "stages" a
workflow pack (GET /api/codebases -> item_packs); the pack's graph (GET /api/packs/<pack>/graph)
lists its stages, and every item on the project's board sits in the stage whose workflow its
standing run belongs to. Mirrors the console (its Zm/Cde/uf functions):
  - map stages  = graph.stages with inFlow, in graph order; id = the stage's workflow
  - landed      = the document's exit stage, else the last map stage; drawn as "Merged"
  - in flight   = items whose standing.state is running / waiting / queued, placed by
                  standing run -> run.pack.workflow (or run.workflow) -> stage
  - working     = in-flight items whose standing.state is running
  - needs you   = items with an open Attention Queue entry for the same item key
  - to decide   = failed / stopped items (the console lists them beside the map, not on it)
  - merged      = done items merged in the last 7 days, counted on the landed stage
Which project: config `project` (codebase id or name), else the first one that stages a pack
(the console's own default); config `pack` picks among several.

Attention Queue (served on demand by agent.py at /api/attention, not polled): GET /api/runs/attention
-> items[], each one thing waiting on a person (an ask, an approval gate, a usage limit, a stopped
item...). The dial flashes when a ref it has not seen appears. `inject_test()` adds a fake entry so
the alert can be tried without a real workflow asking anything.
"""
import itertools
import re
import threading
import time
import urllib.parse

from . import ProviderError
from .archon import _base, _get
from .util import iso_to_epoch

ACTIVE = ("running", "waiting", "queued")
DECIDE = ("failed", "stopped")
MERGED_DAYS = 7
MAX_STAGES = 12
MAX_TITLES = 2

_ASCII = {"—": "-", "–": "-", "‘": "'", "’": "'", "“": '"', "”": '"',
          "…": "...", " ": " ", "→": "->", "·": "|"}


def _text(s, n: int) -> str:
    """One line of plain ASCII (the dial's fonts have nothing else), cut to n characters."""
    s = "".join(_ASCII.get(c, c) for c in str(s or ""))
    s = re.sub(r"\s+", " ", s.encode("ascii", "ignore").decode()).strip()
    s = re.sub(r"\*\*|`|^#+ ", "", s)            # markdown markup reads as noise on a 2" screen
    return s if len(s) <= n else s[:n - 3].rstrip() + "..."


def _label(workflow: str, prefix: str) -> str:
    """archon-build-queue -> Build queue (the console's Km(), minus the pack's shared prefix)."""
    w = workflow[len(prefix):] if prefix and workflow.startswith(prefix) else workflow
    w = re.sub(r"[_-]+", " ", w).strip() or workflow
    return w[0].upper() + w[1:]


def _common_prefix(names: list) -> str:
    if len(names) < 2:
        return ""
    p = names[0]
    for n in names[1:]:
        while not n.startswith(p):
            p = p[:-1]
    return p[:p.rfind("-") + 1] if "-" in p else ""     # whole words only: "archon-", never "archon-b"


# ------------------------------------------------------------------ factory
def _pick_project(cfg: dict) -> tuple:
    codebases = _get(cfg, "/api/codebases", ttl=60)
    if isinstance(codebases, dict):
        codebases = codebases.get("codebases") or []
    want = str(cfg.get("project") or "").strip()
    for cb in codebases:
        packs = cb.get("item_packs") or []
        if want and want not in (cb.get("id"), cb.get("name")):
            continue
        if not packs:
            if want:
                raise ProviderError(f"{_text(cb.get('name'), 30)} stages no pack")
            continue
        pack = cfg.get("pack") or packs[0]
        if pack not in packs:
            raise ProviderError(f"{_text(cb.get('name'), 24)} does not stage {pack}")
        return cb, pack
    raise ProviderError(f"no project {want}" if want else "no project stages a pack")


def _items(cfg: dict, project: str, pack: str, states: tuple, since: str, pages: int = 5) -> list:
    out, after = [], None
    for _ in range(pages):
        q = {"project": project, "pack": pack, "states": ",".join(states), "limit": 100}
        q.update({"after": after} if after else {"since": since})
        data = _get(cfg, "/api/items/window?" + urllib.parse.urlencode(q), ttl=5)
        out += data.get("items") or []
        after = data.get("next")
        if not after:
            break
    return out


def _needs_you_keys(cfg: dict) -> set:
    try:
        return {(a.get("item") or {}).get("key") for a in attention_raw(cfg) if a.get("item")}
    except ProviderError:
        return set()


def _cards(graph: dict, ids: list, landed: int, prefix: str) -> list:
    """The map's cards, in flow order: one per group (the pack document's grouping), and one per
    stage that no group claims. Each card = {"label", "stages": [stage ids]}."""
    group_of, groups = {}, []
    for g in graph.get("groups") or []:
        members = [s for s in g.get("stages") or [] if s in ids]
        if members:
            groups.append({"label": _text(g.get("name"), 24), "stages": members})
            for s in members:
                group_of.setdefault(s, len(groups) - 1)
    cards, emitted = [], set()
    for i, sid in enumerate(ids):
        gi = group_of.get(sid)
        if gi is None:
            cards.append({"label": "Merged" if i == landed else _label(sid, prefix), "stages": [sid]})
        elif gi not in emitted:
            emitted.add(gi)
            cards.append(groups[gi])
    return cards


def _short(name) -> str:
    """owner/repo -> repo; vendor.pack-name -> pack-name."""
    return str(name or "?").rsplit("/", 1)[-1].rsplit(".", 1)[-1]


def fetch(cfg: dict) -> dict:
    if cfg.get("demo"):
        return _demo()
    cb, pack = _pick_project(cfg)
    graph = _get(cfg, f"/api/packs/{urllib.parse.quote(pack, safe='')}/graph?codebaseId={cb['id']}", ttl=60)
    ids = [s["workflow"] for s in graph.get("stages") or [] if s.get("inFlow")]
    if not ids:
        raise ProviderError(f"pack {_short(pack)} has no stages on the map")
    exit_stage = (graph.get("document") or {}).get("exit")
    landed = ids.index(exit_stage) if exit_stage in ids else len(ids) - 1
    prefix = _common_prefix(ids)
    by_name = {s.get("name"): s["workflow"] for s in graph.get("stages") or []}
    cards = _cards(graph, ids, landed, prefix)[:MAX_STAGES]
    card_of = {sid: ci for ci, c in enumerate(cards) for sid in c["stages"]}

    active = _items(cfg, cb["id"], pack, ACTIVE + DECIDE, "1970-01-01")
    week_ago = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(time.time() - MERGED_DAYS * 86400))
    done = _items(cfg, cb["id"], pack, ("done",), week_ago, pages=2)
    asks = _needs_you_keys(cfg)

    rows = [{"label": c["label"], "items": 0, "working": 0, "need_you": 0, "titles": [], "_per": {}} for c in cards]
    tot = {"items": 0, "working": 0, "need_you": 0, "decide": 0, "off_map": 0}
    for it in active:
        st = it.get("standing") or {}
        if st.get("pack") not in (None, pack):
            continue
        if st.get("state") in DECIDE:
            tot["decide"] += 1
            continue
        run = next((r for r in it.get("runs") or [] if r.get("id") == st.get("runId")), None)
        wf = None
        if run:
            wf = (run.get("pack") or {}).get("workflow") or by_name.get(run.get("workflow")) or run.get("workflow")
        if wf not in card_of:
            tot["off_map"] += 1
            continue
        row = rows[card_of[wf]]
        item = it.get("item") or {}
        need = item.get("key") in asks
        working = st.get("state") == "running"
        row["items"] += 1
        row["working"] += working
        row["need_you"] += need
        row["_per"][wf] = row["_per"].get(wf, 0) + 1
        tot["items"] += 1
        tot["working"] += working
        tot["need_you"] += need
        title = _text(item.get("title") or item.get("key"), 40)
        if need:                                # an item that needs you is always named, first
            row["titles"] = ([title] + row["titles"])[:MAX_TITLES]
        elif len(row["titles"]) < MAX_TITLES:
            row["titles"].append(title)
    merged = len(done)
    if ids[landed] in card_of:
        rows[card_of[ids[landed]]]["items"] += merged
        rows[card_of[ids[landed]]]["_per"]["merged"] = merged
    for row, card in zip(rows, cards):          # "Link 1 | Triage 2": where inside a group the items are
        per = row.pop("_per")
        if len(card["stages"]) > 1:
            parts = [f"{_label(sid, prefix)} {per[sid]}" for sid in card["stages"] if per.get(sid)]
            if per.get("merged"):
                parts.append(f"merged {per['merged']}")
            row["detail"] = _text(" | ".join(parts), 60)
        else:
            row["detail"] = ""

    return {"kind": "factory", "plan": _text(_short(cb.get("name")), 30),
            "factory": {"project": _text(_short(cb.get("name")), 30), "pack": _text(_short(pack), 30),
                        "landed": card_of.get(ids[landed], len(rows) - 1), "stages": rows,
                        "merged_7d": merged, **tot}}


def _demo() -> dict:
    """A made-up sdlc factory whose counts drift every minute: for checking the screen without data."""
    t = int(time.time() // 60)
    names = ["Intake", "Build queue", "Build pick", "Merge queue", "Discoveries", "Split", "Merge pick", "Merged"]
    titles = ["Fix flaky login test", "Add CSV export", "Dark mode for settings", "Bump LVGL to 9.3",
              "Retry on 429 from Kiro", "Split ui.cpp", "Docs: wiring diagram", "Cache pack graph"]
    rows = []
    for i, n in enumerate(names):
        items = (t * (i + 3) + i * 7) % 4 if i < len(names) - 1 else 6 + t % 5
        working = min(items, (t + i) % 2) if i < len(names) - 1 else 0
        need = 1 if i == 3 and t % 3 else 0
        rows.append({"label": n, "items": items, "working": working, "need_you": min(need, items), "detail": "",
                     "titles": [titles[(i + k) % len(titles)] for k in range(min(items, MAX_TITLES))]})
    live = rows[:-1]
    return {"kind": "factory", "plan": "demo-project",
            "factory": {"project": "demo-project", "pack": "sdlc", "landed": len(rows) - 1, "stages": rows,
                        "merged_7d": rows[-1]["items"], "items": sum(r["items"] for r in live),
                        "working": sum(r["working"] for r in live), "need_you": sum(r["need_you"] for r in live),
                        "decide": t % 2, "off_map": 0}}


# ------------------------------------------------------------------ attention queue
_test_items: list = []                       # [(expires_at, item)] injected by /api/attention/test
_test_lock = threading.Lock()
_test_seq = itertools.count(1)


def attention_raw(cfg: dict) -> list:
    data = _get(cfg, "/api/runs/attention", ttl=2, timeout=5.0)
    items = data.get("items") if isinstance(data, dict) else None
    if not isinstance(items, list):
        raise ProviderError(f"unexpected attention answer: {str(data)[:80]}")
    return items


def _what(a: dict) -> str:
    """The line the dial shows: the question itself where there is one, else what went wrong."""
    k = a.get("kind")
    if k in ("attention", "awaiting_response"):
        return a.get("message") or "a run is asking you something"
    if k == "usage_limit":
        reset = iso_to_epoch(a.get("resetAt"))
        when = time.strftime(" until %I:%M %p", time.localtime(reset)).replace(" 0", " ") if reset else ""
        return f"{a.get('provider') or 'a provider'} usage limit reached{when}"
    if k == "stopped":
        s = a.get("stoppedIn") or {}
        return a.get("summary") or f"{s.get('workflow') or 'a run'} ended and nothing followed"
    if k == "overdue_wait":
        w = (a.get("waits") or [{}])[0]
        return f"waiting past its deadline for {w.get('event') or 'an event'}"
    if k == "refused_start":
        return f"start refused: {(a.get('start') or {}).get('reason') or 'unknown reason'}"
    if k == "owner_lost":
        return "the run lost its owner"
    if k == "unreadable":
        return f"unreadable run: {a.get('reason') or ''}"
    return (k or "attention").replace("_", " ")


def _digest(a: dict) -> dict:
    run = a.get("run") or a.get("waitingIn") or a.get("stoppedIn") or {}
    item = a.get("item") or {}
    form = a.get("form") or ""
    return {"ref": str(a.get("ref") or ""), "kind": a.get("kind") or "",
            "project": _text((a.get("project") or {}).get("name"), 30),
            "item": _text(item.get("title") or item.get("key"), 40),
            "workflow": _text(str(run.get("workflow") or "").rsplit("/", 1)[-1], 30),
            "node": _text(run.get("node"), 30),
            "form": form, "options": len(a.get("options") or []),
            "priority": bool(a.get("priority")),
            "paused_at": iso_to_epoch(a.get("pausedAt")),
            "message": _text(_what(a), 200)}


def inject_test(message: str = "", seconds: int = 120) -> dict:
    """A fake queue entry that lives for `seconds`: proves the alert end to end."""
    n = next(_test_seq)
    item = {"ref": f"pucky-test-{n}", "kind": "attention", "project": "pucky", "item": f"Test alert #{n}",
            "workflow": "pucky:selftest", "node": "approve", "form": "approval", "options": 2,
            "priority": False, "paused_at": int(time.time()),
            "message": _text(message or "This is a test. Should Pucky keep flashing when Archon needs you?", 200)}
    with _test_lock:
        _test_items.append((time.time() + max(5, min(int(seconds), 3600)), item))
    return item


def clear_tests() -> None:
    with _test_lock:
        _test_items.clear()


def attention(cfg: dict) -> dict:
    """The queue, digested for the dial: priority first, then oldest first; `count` is the true total."""
    now = time.time()
    with _test_lock:
        _test_items[:] = [(t, i) for t, i in _test_items if t > now]
        tests = [i for _, i in _test_items]
    try:
        real = [_digest(a) for a in attention_raw(cfg)]
    except ProviderError:
        if not tests:                       # a failed read is not an empty queue: let the dial keep its view
            raise
        real = []                           # Archon down, but a test entry should still reach the dial
    items = real + tests
    items.sort(key=lambda i: (not i["priority"], i["paused_at"] or 0))
    return {"now": int(now), "count": len(items), "items": items[:int(cfg.get("max_attention", 6))]}
