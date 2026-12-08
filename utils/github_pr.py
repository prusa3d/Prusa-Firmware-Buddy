"""Minimal GitHub REST client for the checks that Holly runs on pull requests.

Each check marks its comments and reviews with its own marker, so that it
finds and updates only its own.
"""

import requests

GITHUB_API = 'https://api.github.com'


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


class PullRequest:

    def __init__(self, github: GitHub, number: int, marker: str):
        self.github = github
        self.marker = marker
        self.pr_url = f'{github.repo_url}/pulls/{number}'
        self.issue_url = f'{github.repo_url}/issues/{number}'

    def head(self) -> str:
        return self.github.request('GET', self.pr_url)['head']['sha']

    def own_reviews(self) -> list:
        return [
            r for r in self.github.paginated(f'{self.pr_url}/reviews')
            if self.marker in (r['body'] or '') and r['state'] == 'APPROVED'
        ]

    def own_comments(self) -> list:
        return [
            c for c in self.github.paginated(f'{self.issue_url}/comments')
            if self.marker in (c['body'] or '')
        ]

    def approve(self, head: str, body: str):
        if any(r['commit_id'] == head for r in self.own_reviews()):
            return
        self.github.request('POST',
                            f'{self.pr_url}/reviews',
                            json={
                                'commit_id': head,
                                'event': 'APPROVE',
                                'body': f'{self.marker}\n{body}',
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
        body = f'{self.marker}\n{body}'
        if own:
            self.github.request('PATCH', own[0]['url'], json={'body': body})
        else:
            self.github.request('POST',
                                f'{self.issue_url}/comments',
                                json={'body': body})
