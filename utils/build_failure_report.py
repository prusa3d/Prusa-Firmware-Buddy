#!/usr/bin/env python3
"""Tell a pull request in a comment why its Holly build failed.

`summarize` picks the reason out of the log of a failed step. The pipeline
collects the reasons of all failed steps, one file each, and `post` puts them
into one comment on the pull request. A later build updates the comment, and
deletes it once the build passes.

A report file holds the stage on its first line, the item of the stage (a
preset of the build matrix, or empty) on the second, `markdown` or `text` on
the third and the reason after that.
"""

import argparse
import os
import re
import sys
from pathlib import Path

from github_pr import GitHub, PullRequest

MARKER = '<!-- build-failure-report -->'
MAX_LINES = 10
MAX_LINE_LENGTH = 300
MAX_DIFF_LINES = 100
NO_SPACE = 'No space left on device'

WORKSPACE_RE = re.compile(r'\S*/workspace/[^/\s]+/')
LINKER_RE = re.compile(r'^\S*/(ld|collect2)(\.exe)?:')
BUILD_ERROR_RE = re.compile(r'\b(fatal )?error\b:|: undefined reference to |'
                            r'multiple definition of |'
                            r"region `\w+' overflowed|will not fit in region")
BUILD_ERROR_NOISE_RE = re.compile(
    r'^collect2: error: ld returned|error: script returned exit code')
CTEST_FAILED = 'The following tests FAILED:'
PREK_FAILED_RE = re.compile(r'^(.+?)\.{3,}.*Failed$')
DIFF_FILE_RE = re.compile(r'^diff --git a/(\S+) ')


def clean(line: str) -> str:
    line = WORKSPACE_RE.sub('', line.rstrip())
    line = LINKER_RE.sub(r'\1:', line)
    if len(line) > MAX_LINE_LENGTH:
        line = line[:MAX_LINE_LENGTH] + '...'
    return line


def unique(lines: list[str]) -> list[str]:
    return list(dict.fromkeys(lines))


def code_block(lines: list[str], language: str = '') -> str:
    if len(lines) > MAX_LINES:
        lines = lines[:MAX_LINES] + [f'... {len(lines) - MAX_LINES} more']
    return '\n'.join([f'```{language}', *lines, '```'])


def build_errors(lines: list[str]) -> list[str]:
    errors = []
    for i, line in enumerate(lines):
        if line.startswith('CMake Error'):
            errors.append(clean(line))
            for follow in lines[i + 1:i + 4]:
                if not follow.startswith('  ') or not follow.strip():
                    break
                errors.append(clean(follow))
        elif BUILD_ERROR_RE.search(
                line) and not BUILD_ERROR_NOISE_RE.search(line):
            errors.append(clean(line))
    return unique(errors)


def failed_tests(lines: list[str]) -> list[str]:
    if CTEST_FAILED not in lines:
        return []
    tests = []
    for line in lines[lines.index(CTEST_FAILED) + 1:]:
        if not line.strip() or not line[0].isspace():
            break
        tests.append(line.strip())
    return tests


def formatting(lines: list[str]) -> str | None:
    hooks = [m.group(1) for line in lines if (m := PREK_FAILED_RE.match(line))]
    if not hooks:
        return None
    files = unique(
        [m.group(1) for line in lines if (m := DIFF_FILE_RE.match(line))])
    out = ['Failed hooks: ' + ', '.join(f'`{hook}`' for hook in hooks)]
    if files:
        out.append('Files: ' + ', '.join(f'`{file}`' for file in files))
    if 'All changes made by hooks:' in lines:
        diff = lines[lines.index('All changes made by hooks:') + 1:]
        if len(diff) > MAX_DIFF_LINES:
            diff = diff[:MAX_DIFF_LINES] + [
                f'... {len(diff) - MAX_DIFF_LINES} more lines'
            ]
        out += [
            '', '<details><summary>Changes made by the hooks</summary>', '',
            '```diff', *diff, '```', '</details>'
        ]
    return '\n'.join(out)


def tail(lines: list[str]) -> list[str]:
    """The last lines of the log, without the shell trace."""
    meaningful = [
        clean(line) for line in lines
        if line.strip() and not line.startswith('+ ')
    ]
    return meaningful[-MAX_LINES:]


def summarize(kind: str, log: str) -> str:
    lines = log.splitlines()
    if NO_SPACE in log:
        return f'Holly ran out of disk space (`{NO_SPACE}`). Rebuild later.'
    if kind == 'format':
        if text := formatting(lines):
            return text
    if kind == 'tests':
        if tests := failed_tests(lines):
            return code_block(tests)
    if kind in ('build', 'tests'):
        if errors := build_errors(lines):
            return code_block(errors)
    return code_block(tail(lines))


def render_text(text: str) -> str:
    if NO_SPACE in text:
        return f'Holly ran out of disk space (`{NO_SPACE}`). Rebuild later.'
    return code_block([clean(line) for line in text.splitlines()])


def read_reports(directory: Path) -> list[tuple[str, str, str]]:
    """The reports as (stage, item, markdown), in the order of their files."""
    reports = []
    if not directory.is_dir():
        return reports
    files = sorted(directory.iterdir(), key=lambda f: int(f.stem))
    for file in files:
        stage, item, kind, text = (file.read_text().split('\n', 3) +
                                   [''] * 3)[:4]
        text = text.strip()
        if kind == 'text':
            text = render_text(text)
        reports.append((stage, item, text))
    return reports


def comment(reports: list[tuple[str, str, str]], result: str,
            build_url: str) -> str:
    build = f'[Build #{build_url.rstrip("/").rsplit("/", 1)[-1]}]({build_url})'
    out = [
        f'{build} {"failed" if result == "FAILURE" else "is " + result.lower()}:'
    ]
    if not reports:
        out.append(
            f'\nThe reason is not known, see the [log]({build_url}console).')
        return '\n'.join(out)

    # The same reason for several items of a stage (usually the same error in
    # all presets) goes in once.
    groups: dict[tuple[str, str], list[str]] = {}
    for stage, item, text in reports:
        groups.setdefault((stage, text), [])
        if item:
            groups[(stage, text)].append(item)
    for (stage, text), items in groups.items():
        heading = f'**{stage}**'
        if items:
            heading += ' ' + ', '.join(f'`{item}`' for item in items)
        out += ['', heading, text or 'See the log.']
    return '\n'.join(out)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest='command', required=True)

    summarize_parser = commands.add_parser(
        'summarize', help='print why a step failed, from its log')
    summarize_parser.add_argument('kind',
                                  choices=['build', 'tests', 'format', 'log'])
    summarize_parser.add_argument('log', type=Path)

    post_parser = commands.add_parser(
        'post', help='update the comment on the PR from the reports')
    post_parser.add_argument('reports', type=Path)
    post_parser.add_argument('--repo', required=True, help='owner/name')
    post_parser.add_argument('--pr', required=True, type=int)
    post_parser.add_argument('--result',
                             required=True,
                             help='result of the build (SUCCESS, FAILURE...)')
    post_parser.add_argument('--build-url', required=True)
    post_parser.add_argument('--dry-run',
                             action='store_true',
                             help='only print the comment')
    args = parser.parse_args()

    if args.command == 'summarize':
        print(summarize(args.kind, args.log.read_text(errors='replace')))
        return 0

    reports = read_reports(args.reports)
    body = None
    if reports or args.result != 'SUCCESS':
        body = comment(reports, args.result, args.build_url)
    print(body or 'Build passed, removing the comment.')
    if not args.dry_run:
        github = GitHub(args.repo, os.environ['GITHUB_TOKEN'])
        PullRequest(github, args.pr, MARKER).set_comment(body)
    return 0


if __name__ == '__main__':
    sys.exit(main())
