#!/usr/bin/env python3
"""Checks the relative links and #anchors in the project's Markdown files.

    python3 tools/check_links.py [ROOT]

Looks at README.md, AGENTS.md, TODO.md and docs/*.md (not the submodules).
A link must name an existing file or directory; an anchor must match a
heading of the target as GitHub makes it (lower case, punctuation removed,
spaces to hyphens, -1, -2 for repeats). External links (http, mailto) are not
fetched. Exit code 1 when something is broken.
"""
import os
import re
import sys

LINK = re.compile(r'(?<!!)\[(?:[^\]\[]|\[[^\]]*\])*\]\(([^)\s]+)(?:\s+"[^"]*")?\)')
HEADING = re.compile(r'^(#{1,6})\s+(.*?)\s*#*\s*$')
FENCE = re.compile(r'^\s*(```|~~~)')


def slug(text):
    text = re.sub(r'`([^`]*)`', r'\1', text)  # code spans keep their text
    text = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', text)  # links keep their text
    text = text.strip().lower()
    text = re.sub(r'[^\w\- ]', '', text)  # GitHub keeps letters, digits, _, - and spaces
    return text.replace(' ', '-')


def lines_outside_code(path):
    fenced = False
    with open(path, encoding='utf-8') as file:
        for number, line in enumerate(file, 1):
            if FENCE.match(line):
                fenced = not fenced
                continue
            if not fenced:
                yield number, line


def anchors(path, cache={}):
    if path not in cache:
        found = set()
        counts = {}
        for _, line in lines_outside_code(path):
            match = HEADING.match(line)
            if not match:
                continue
            base = slug(match.group(2))
            count = counts.get(base, 0)
            counts[base] = count + 1
            found.add(base if count == 0 else '%s-%d' % (base, count))
        cache[path] = found
    return cache[path]


def check(root):
    files = [os.path.join(root, name) for name in ('README.md', 'AGENTS.md', 'TODO.md')]
    docs = os.path.join(root, 'docs')
    files += sorted(os.path.join(docs, name) for name in os.listdir(docs) if name.endswith('.md'))
    problems = []
    for path in files:
        if not os.path.exists(path):
            continue
        for number, line in lines_outside_code(path):
            line = re.sub(r'`[^`]*`', '', line)  # links inside code spans are text
            for target in LINK.findall(line):
                if re.match(r'^[a-z][a-z0-9+.-]*:', target):
                    continue  # http:, https:, mailto:
                where = '%s:%d' % (os.path.relpath(path, root), number)
                file_part, _, anchor = target.partition('#')
                destination = os.path.normpath(os.path.join(os.path.dirname(path), file_part)) if file_part else path
                if not os.path.exists(destination):
                    problems.append('%s: missing file %s' % (where, target))
                    continue
                if anchor and destination.endswith('.md') and anchor not in anchors(destination):
                    problems.append('%s: missing anchor %s' % (where, target))
    return problems


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
    problems = check(root)
    for problem in problems:
        print(problem)
    print('%d broken links' % len(problems))
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
