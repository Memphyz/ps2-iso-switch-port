"""Check every Markdown link in the docs: the file must exist and the
#anchor must match a heading (GitHub's slug rules).

    python switch/tools/check_doc_links.py           # report broken links
    python switch/tools/check_doc_links.py --resolve  # also rewrite #?<heading start>

`#?<start>` is a shorthand for writing indexes: it becomes the slug of the
first heading of the target that equals <start>, or else starts with it
(heading text compared without the leading #s and backticks).
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FILES = [*sorted((ROOT / "docs").rglob("*.md")), ROOT / "README.md", ROOT / "CLAUDE.md"]
LINK = re.compile(r"\]\(([^)\n]+)\)")


def plain(heading):
    return re.sub(r"[`*]", "", heading).strip()


def slug(heading):
    s = plain(heading).lower()
    s = re.sub(r"[^\w\- ]", "", s)
    return s.replace(" ", "-")


def headings(path):
    out, fence = [], False
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("```"):
            fence = not fence
        elif not fence and re.match(r"#{1,6} ", line):
            out.append(line.lstrip("#").strip())
    return out


def anchors(path):
    seen, out = {}, set()
    for h in headings(path):
        s = slug(h)
        n = seen.get(s, 0)
        out.add(s if n == 0 else f"{s}-{n}")
        seen[s] = n + 1
    return out


def main():
    resolve = "--resolve" in sys.argv
    bad = 0
    for f in FILES:
        text = f.read_text(encoding="utf-8")

        def fix(m):
            nonlocal bad
            target = m.group(1)
            if re.match(r"[a-z]+:", target):
                return m.group(0)
            path, _, anchor = target.partition("#")
            dest = (f.parent / path).resolve() if path else f
            if not dest.exists():
                print(f"{f.relative_to(ROOT)}: missing file {target}")
                bad += 1
                return m.group(0)
            if not anchor or dest.is_dir():
                return m.group(0)
            if anchor.startswith("?"):
                want = anchor[1:].replace("%20", " ")
                hs = headings(dest)
                hit = next((h for h in hs if plain(h) == want), None) or next(
                    (h for h in hs if plain(h).startswith(want)), None)
                if hit is None:
                    print(f"{f.relative_to(ROOT)}: no heading starting with '{want}' in {path}")
                    bad += 1
                    return m.group(0)
                if resolve:
                    return f"]({path}#{slug(hit)})"
                return m.group(0)
            if anchor not in anchors(dest):
                print(f"{f.relative_to(ROOT)}: missing anchor {target}")
                bad += 1
            return m.group(0)

        new = LINK.sub(fix, text)
        if resolve and new != text:
            f.write_text(new, encoding="utf-8")
    print("ok" if not bad else f"{bad} broken")
    return 1 if bad else 0


sys.exit(main())
