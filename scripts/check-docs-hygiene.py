#!/usr/bin/env python3
"""Agent First docs hygiene guard:
1. AGENTS.md stays <= 24576 bytes (24 KiB resident budget).
2. Every active docs/**/*.md (excluding docs/history/) is linked from root llms.txt (single index SSOT).
3. Active docs headings contain no batch-log tags (B-xxx / IMP-xxx batch prefixes; DB-10 feature code excluded).
"""
from pathlib import Path
import re
import sys

def has_batch_tag(line: str) -> bool:
    for tag in ('B-', 'IMP-', 'FE-', 'DS-'):
        pos = 0
        while True:
            idx = line.find(tag, pos)
            if idx < 0:
                break
            prev = line[idx - 1] if idx > 0 else ' '
            nxt = line[idx + len(tag)] if idx + len(tag) < len(line) else ''
            pos_ok = idx == 0 or not prev.isalnum()
            if pos_ok and nxt.isdigit():
                return True
            pos = idx + len(tag)
    return False

def main() -> int:
    root = Path(__file__).resolve().parent.parent
    errors = []
    ag_bytes = (root / 'AGENTS.md').stat().st_size
    if ag_bytes > 24576:
        errors.append(f'AGENTS.md size {ag_bytes} exceeds 24576 bytes (24 KiB budget)')

    llms = (root / 'llms.txt').read_text(encoding='utf-8')
    linked = set()
    for m in re.finditer(r'\]\(([^)\s#]+)', llms):
        tgt = m.group(1).strip('<>')
        if tgt.startswith(('http://', 'https://')):
            continue
        norm = (root / tgt).resolve()
        try:
            rel = norm.relative_to(root.resolve()).as_posix()
            linked.add(rel)
        except ValueError:
            pass

    active = []
    for p in sorted((root / 'docs').rglob('*.md')):
        rel = p.relative_to(root).as_posix()
        if '/history/' in '/' + rel or rel.startswith('docs/history/'):
            continue
        active.append(rel)
        if rel not in linked:
            errors.append(f'{rel} is not linked from llms.txt (orphan or missing index entry)')
        for i, line in enumerate(p.read_text(encoding='utf-8').splitlines(), 1):
            if line.startswith('#') and has_batch_tag(line):
                errors.append(f'{rel}:{i} heading contains batch tag: {line[:80]}')

    if errors:
        print('docs hygiene check FAILED:')
        for e in errors:
            print(' -', e)
        return 1
    print(f'docs hygiene check passed: AGENTS.md={ag_bytes} bytes (<=24576), active docs indexed={len(active)}, headings batch-free')
    return 0

if __name__ == '__main__':
    sys.exit(main())
