#!/usr/bin/env python3
"""Static guardrails for the unified drawing/scrolling path.

Apps must use ui_scroll_view_* (or the retained-lite ui_w_* widgets) instead of
shipping their own deferred-scroll state machine or strip-copy loop.
"""
import pathlib
import re
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
ROOTS = [REPO / "src" / "apps", REPO / "src" / "bin"]

BANNED = [
    (re.compile(r"\bui_scroll_defer_"), "app-local deferred-scroll state machine"),
    (re.compile(r"\bUI_OVERFLOW_SCROLL\b"), "generic overflow scroll instead of a scroll view"),
    (re.compile(r"\bgfx_scroll_rect\s*\("), "app-local strip copy instead of ui_scroll_view_commit"),
    (re.compile(r"\bui_scrollbar_event\s*\("), "raw scrollbar input instead of ui_scroll_view_event"),
]


def main() -> int:
    failures = []
    files = 0
    for root in ROOTS:
        for path in sorted(root.rglob("*.[ch]")):
            files += 1
            rel = path.relative_to(REPO)
            for lineno, line in enumerate(path.read_text(errors="replace").splitlines(), 1):
                code = line.split("/*", 1)[0].split("//", 1)[0]
                if code.lstrip().startswith("*"):
                    code = ""
                code = re.sub(r'"(?:\\.|[^"\\])*"', '""', code)
                for rx, why in BANNED:
                    if rx.search(code):
                        failures.append(f"{rel}:{lineno}: {why}")
    if failures:
        print("draw audit FAILED")
        for item in failures:
            print("  " + item)
        return 1
    print(f"draw audit OK ({files} app source files; shared scroll policy only)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
