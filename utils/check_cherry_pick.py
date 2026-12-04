#!/usr/bin/env python3
"""Check that a pull request into a release branch only cherry-picks from private.

Every commit of the pull request has to have its original in the source branch
(private): either named by the `(cherry picked from commit X)` line that
`git cherry-pick -x` adds, or found by the same subject. The changed lines of
both commits have to be the same; context and line numbers may differ.

When every commit matches, the pull request gets an approving review.
Otherwise a comment lists the commits that do not match and how they differ,
and an earlier approval of this check is dismissed.

With --recheck-from, the release pull requests with such a comment are checked
again, so that they get approved once their originals land in the source.
"""

import argparse
import difflib
import os
import re
import subprocess
import sys
from dataclasses import dataclass

import requests

MARKER = '<!-- check-cherry-pick -->'
CHERRY_PICK_RE = re.compile(r'^\(cherry picked from commit ([0-9a-f]{40})\)$',
                            re.MULTILINE)
GITHUB_API = 'https://api.github.com'
RELEASE_PREFIX = 'RELEASE-'
MAX_DIFF_LINES = 200


def git(*args: str) -> str:
    return subprocess.run(['git', *args],
                          check=True,
                          capture_output=True,
                          text=True).stdout


def is_ancestor(commit: str, branch: str) -> bool:
    return subprocess.run(
        ['git', 'merge-base', '--is-ancestor', commit, branch],
        capture_output=True).returncode == 0


def changed_lines(commit: str) -> list[str]:
    """The commit's diff without context, line numbers and blob ids."""
    patch = git('diff-tree', '-p', '-U0', '--no-renames', '--binary',
                '--no-color', '--no-ext-diff', '--root', commit)
    result = []
    # The first line is the commit id.
    for line in patch.splitlines()[1:]:
        if line.startswith('index '):
            continue
        if line.startswith('@@'):
            line = '@@'
        result.append(line)
    return result


@dataclass
class Result:
    commit: str
    subject: str
    original: str | None = None
    problem: str | None = None
    diff: list[str] | None = None


def find_by_subject(subject: str, candidates: dict[str, list[str]],
                    lines: list[str]) -> tuple[str | None, list[str]]:
    """Original with the same subject; prefers one with the same diff."""
    found = candidates.get(subject, [])
    for candidate in found:
        if changed_lines(candidate) == lines:
            return candidate, found
    return (found[0] if found else None), found


def check_commit(commit: str, source: str,
                 candidates: dict[str, list[str]]) -> Result:
    subject, body = git('log', '-1', '--format=%s%x00%B',
                        commit).split('\0', 1)
    result = Result(commit=commit, subject=subject)

    if len(git('log', '-1', '--format=%P', commit).split()) > 1:
        result.problem = 'is a merge commit'
        return result

    lines = changed_lines(commit)
    # Picking a pick adds another line; the last one is the closest.
    picked = CHERRY_PICK_RE.findall(body)[-1:]
    if picked and is_ancestor(picked[0], source):
        original = picked[0]
    else:
        # A commit picked from the original PR's branch gets another id when
        # that PR is rebased into the source.
        original, found = find_by_subject(subject, candidates, lines)
        if original is None:
            result.problem = f'has no commit with the same subject in `{source}`'
            if picked:
                result.problem += f' (picked from {picked[0][:10]}: is its PR merged yet?)'
            return result
        if len(found) > 1:
            others = ', '.join(c[:10] for c in found if c != original)
            result.subject += f' (same subject also in {others})'

    result.original = original
    original_lines = changed_lines(original)
    if original_lines != lines:
        result.problem = f'differs from {original[:10]}'
        result.diff = list(
            difflib.unified_diff(original_lines,
                                 lines,
                                 fromfile=original[:10],
                                 tofile=commit[:10],
                                 lineterm='',
                                 n=2))
    return result


def subjects(base: str, source: str) -> dict[str, list[str]]:
    """Subjects of the source commits that the base does not have."""
    fork_point = git('merge-base', base, source).strip()
    result: dict[str, list[str]] = {}
    for line in git('log', '--no-merges', '--format=%H %s',
                    f'{fork_point}..{source}').splitlines():
        sha, _, subject = line.partition(' ')
        result.setdefault(subject, []).append(sha)
    return result


def report(results: list[Result], source: str) -> str:
    bad = [r for r in results if r.problem]
    if not bad:
        return (
            f'All {len(results)} commits are cherry-picked from `{source}` '
            'with the same changed lines.')

    out = [
        f'{len(bad)} of {len(results)} commits do not match a commit in `{source}`:',
        ''
    ]
    for r in bad:
        out.append(f'- {r.commit[:10]} {r.subject}: {r.problem}')
    for r in bad:
        if not r.diff:
            continue
        diff = r.diff
        if len(diff) > MAX_DIFF_LINES:
            diff = diff[:MAX_DIFF_LINES] + [
                f'... {len(r.diff) - MAX_DIFF_LINES} more lines'
            ]
        out += [
            '',
            f'<details><summary>{r.commit[:10]} {r.subject}</summary>',
            '',
            '```diff',
            *diff,
            '```',
            '</details>',
        ]
    return '\n'.join(out)


class GitHub:

    def __init__(self, repo: str, token: str):
        self.session = requests.Session()
        self.session.headers.update({
            'Authorization': f'Bearer {token}',
            'Accept': 'application/vnd.github+json',
            'X-GitHub-Api-Version': '2022-11-28',
        })
        self.repo_url = f'{GITHUB_API}/repos/{repo}'

    def request(self, method: str, url: str, **kwargs):
        response = self.session.request(method, url, timeout=30, **kwargs)
        response.raise_for_status()
        return response.json() if response.content else None

    def paginated(self, url: str, **params) -> list:
        items = []
        params['per_page'] = 100
        while url:
            response = self.session.get(url, params=params, timeout=30)
            response.raise_for_status()
            items += response.json()
            url = response.links.get('next', {}).get('url')
            # The next link already carries the parameters.
            params = {}
        return items

    def open_release_prs(self) -> list[dict]:
        return [
            pr for pr in self.paginated(f'{self.repo_url}/pulls', state='open')
            if pr['base']['ref'].startswith(RELEASE_PREFIX)
        ]


class PullRequest:

    def __init__(self, github: GitHub, number: int):
        self.github = github
        self.pr_url = f'{github.repo_url}/pulls/{number}'
        self.issue_url = f'{github.repo_url}/issues/{number}'

    def head(self) -> str:
        return self.github.request('GET', self.pr_url)['head']['sha']

    def own_reviews(self) -> list:
        return [
            r for r in self.github.paginated(f'{self.pr_url}/reviews')
            if MARKER in (r['body'] or '') and r['state'] == 'APPROVED'
        ]

    def own_comments(self) -> list:
        return [
            c for c in self.github.paginated(f'{self.issue_url}/comments')
            if MARKER in (c['body'] or '')
        ]

    def approve(self, head: str, body: str):
        if any(r['commit_id'] == head for r in self.own_reviews()):
            return
        self.github.request('POST',
                            f'{self.pr_url}/reviews',
                            json={
                                'commit_id': head,
                                'event': 'APPROVE',
                                'body': f'{MARKER}\n{body}',
                            })

    def dismiss_approvals(self, message: str):
        for review in self.own_reviews():
            self.github.request(
                'PUT',
                f'{self.pr_url}/reviews/{review["id"]}/dismissals',
                json={'message': message})

    def set_comment(self, body: str | None):
        """Creates, updates or (with None) deletes the comment of this check."""
        own = self.own_comments()
        if body is None:
            for comment in own:
                self.github.request('DELETE', comment['url'])
            return
        body = f'{MARKER}\n{body}'
        if own:
            self.github.request('PATCH', own[0]['url'], json={'body': body})
        else:
            self.github.request('POST',
                                f'{self.issue_url}/comments',
                                json={'body': body})


def check(base: str, source: str, head: str, pr: PullRequest | None):
    commits = git('rev-list', '--reverse', f'{base}..{head}').split()
    if not commits:
        print('No commits to check.')
        return

    candidates = subjects(base, source)
    results = [check_commit(c, source, candidates) for c in commits]
    text = report(results, source)
    print(text)
    if not pr:
        return

    if all(not r.problem for r in results):
        pr.set_comment(None)
        pr.approve(head, text)
    else:
        pr.dismiss_approvals(
            'The cherry-picks no longer match, see the comment.')
        pr.set_comment(text)


def recheck(github: GitHub, remote: str, source: str, dry_run: bool):
    """Checks again the release PRs with a comment of this check.

    Their originals may have landed in the source since.
    """
    for data in github.open_release_prs():
        number = data['number']
        base_ref = data['base']['ref']
        pr = PullRequest(github, number)
        if not pr.own_comments():
            continue
        print(f'PR #{number} into {base_ref}:')
        git('fetch', '--quiet', remote,
            f'+refs/heads/{base_ref}:refs/remotes/{remote}/{base_ref}',
            f'+refs/pull/{number}/head:refs/remotes/{remote}/pr/{number}')
        check(f'refs/remotes/{remote}/{base_ref}', source, data['head']['sha'],
              None if dry_run else pr)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--base', help='release branch the PR targets')
    parser.add_argument('--source',
                        required=True,
                        help='branch the commits are picked from')
    parser.add_argument('--head', help='PR head commit (default: from GitHub)')
    parser.add_argument('--repo', help='owner/name, to review on GitHub')
    parser.add_argument('--pr',
                        type=int,
                        help='PR number, to review on GitHub')
    parser.add_argument(
        '--recheck-from',
        metavar='REMOTE',
        help='check again all open release PRs that did not match, '
        'fetching them from REMOTE (needs --repo)')
    parser.add_argument('--dry-run',
                        action='store_true',
                        help='only print the result, change nothing on GitHub')
    args = parser.parse_args()

    github = None
    if args.repo:
        github = GitHub(args.repo, os.environ['GITHUB_TOKEN'])

    if args.recheck_from:
        if not github:
            parser.error('--recheck-from needs --repo')
        recheck(github, args.recheck_from, args.source, args.dry_run)
        return 0

    if not args.base:
        parser.error('give --base, or --recheck-from')
    pr = PullRequest(github, args.pr) if github and args.pr else None
    head = args.head or (pr.head() if pr else None)
    if not head:
        parser.error('give --head, or --repo and --pr')
    check(args.base, args.source, head, None if args.dry_run else pr)
    # Not matching is a normal outcome that wants a human review, not a failure.
    return 0


if __name__ == '__main__':
    sys.exit(main())
