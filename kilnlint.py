"""Checks Kiln.txt: structure, code widths that fit Kiln's panels, quizzes."""
import sys

EX_MAX = 35      # example code in the lesson panel
ED_MAX = 37      # starter / solution in the editor
path = sys.argv[1]
lines = open(path, encoding="ascii").read().split("\n")
units, lessons = [], []
cur = None
block = None
errs = []
known = {"unit", "lesson", "xp", "mode", "task", "question", "code", "start", "solution", "expect",
         "input", "choice", "contains", "need", "hint", "why", "pixel", "end"}
for n, l in enumerate(lines, 1):
    if block:
        if l == "@end":
            block = None
            continue
        if block == "code" and len(l) > EX_MAX:
            errs.append("%d: example line %d chars: %s" % (n, len(l), l))
        if block in ("start", "solution") and len(l) > ED_MAX:
            errs.append("%d: %s line %d chars: %s" % (n, block, len(l), l))
        if block == "choice" and l:
            cur["choices"].append(l)
        cur.setdefault(block, []).append(l)
        continue
    if l.startswith("##"):
        continue
    if l.startswith("@"):
        w, _, arg = l[1:].partition(" ")
        if w not in known:
            errs.append("%d: unknown @%s" % (n, w))
        if w == "unit":
            units.append(arg)
        elif w == "lesson":
            cur = {"title": arg, "line": n, "mode": "run", "choices": [], "need": [], "pixel": [], "why": None, "has_task": False}
            lessons.append(cur)
        elif w in ("code", "start", "solution", "expect", "input", "choice"):
            block = w
            cur.setdefault(w, [])
        elif w in ("task", "question"):
            cur["has_task"] = True
        elif w == "mode":
            cur["mode"] = arg
        elif w == "why":
            cur["why"] = arg
        elif w in ("need", "pixel"):
            cur[w].append(arg)
        continue
    if any(ord(c) > 126 for c in l):
        errs.append("%d: non-ASCII" % n)

titles = set()
for ls in lessons:
    t = ls["title"]
    if t in titles:
        errs.append("duplicate title " + t)
    titles.add(t)
    if len(t) > 30:
        errs.append("long title (%d): %s" % (len(t), t))
    if not ls["has_task"]:
        errs.append("no @task: " + t)
    if ls["mode"] == "quiz":
        stars = [c for c in ls["choices"] if c.startswith("*")]
        if len(stars) != 1 or len(ls["choices"]) < 2 or not ls["why"]:
            errs.append("bad quiz: " + t)
    else:
        if not ls.get("solution"):
            errs.append("no solution: " + t)
        if ls["mode"] == "run" and not ls.get("expect") and not ls["need"]:
            errs.append("nothing checked: " + t)
        if ls["mode"] in ("draw", "free") and not ls["pixel"]:
            errs.append("draw lesson without @pixel: " + t)
        sol = "\n".join(ls.get("solution", []))
        for nd in ls["need"]:
            if nd not in sol:
                errs.append("solution of %s lacks need %r" % (t, nd))
print("%d units, %d lessons (%d quizzes)" % (len(units), len(lessons), sum(l["mode"] == "quiz" for l in lessons)))
for e in errs:
    print("  ", e)
print("OK" if not errs else "%d problems" % len(errs))
