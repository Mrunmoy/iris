#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
"""Deterministic release eligibility gate for Iris GitHub Actions workflows.

Evaluates whether a workflow_run or workflow_dispatch event is eligible to
publish an Iris release, enforcing:
  - Exact-revision successful main-push CI (workflow "CI", event "push",
    branch "main", status "completed", conclusion "success", matching repo & SHA).
  - For automatic workflow_run triggers: an associated merged PR targeting main
    that touches at least one releasable file (workflow-only PRs do not cut
    spurious releases).
  - For manual workflow_dispatch triggers: target commit must reside on main
    and have a verified successful main-push CI run for that exact commit SHA.
  - Duplicate publication prevention (existing tag/release on commit or tag).
"""

from __future__ import annotations

from dataclasses import dataclass
import json
import os
import re
import subprocess
import sys
from typing import Any, Sequence

SHA40_RE = re.compile(r"^[0-9a-f]{40}$")
SEMVER_TAG_RE = re.compile(r"^v[0-9]+\.[0-9]+\.[0-9]+([-.][0-9A-Za-z.]+)?$")
CMAKE_VER_RE = re.compile(r"^\s*VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\b", re.MULTILINE)

# Files that constitute workflow/gating maintenance only; PRs modifying only
# these paths do not trigger automatic versioned releases on merge.
NON_RELEASABLE_EXACT = frozenset(
    {
        "tools/release_gate.py",
        "tools/test_release_gate.py",
    }
)


def is_releasable_path(path: str) -> bool:
    """Return True if changing `path` should trigger an automatic release."""
    normalized = path.removeprefix("./")
    if normalized.startswith(".github/"):
        return False
    if normalized in NON_RELEASABLE_EXACT:
        return False
    return True


@dataclass(frozen=True)
class ReleaseDecision:
    should_release: bool
    target_sha: str
    reason: str


def has_successful_main_ci(
    ci_runs: Sequence[dict[str, Any]],
    *,
    repository: str,
    target_sha: str,
    expected_workflow: str = "CI",
    expected_branch: str = "main",
) -> bool:
    """Return True iff at least one completed successful main-push CI run matches."""
    for run in ci_runs:
        repo_name = (
            run.get("head_repository", {}).get("full_name")
            or run.get("repository", {}).get("full_name")
            or ""
        )
        if (
            run.get("name") == expected_workflow
            and repo_name == repository
            and run.get("head_branch") == expected_branch
            and run.get("event") == "push"
            and run.get("status") == "completed"
            and run.get("conclusion") == "success"
            and run.get("head_sha") == target_sha
        ):
            return True
    return False


def has_merged_pr_to_main(
    pulls: Sequence[dict[str, Any]], *, expected_branch: str = "main"
) -> bool:
    """Return True iff at least one PR associated with the commit merged into main."""
    for pr in pulls:
        base_ref = (pr.get("base") or {}).get("ref")
        if pr.get("merged_at") is not None and base_ref == expected_branch:
            return True
    return False


def evaluate_release_eligibility(
    *,
    event_name: str,
    repository: str,
    workflow_run: dict[str, Any] | None = None,
    dispatch_sha: str = "",
    commit_on_main: bool = True,
    ci_runs: Sequence[dict[str, Any]] = (),
    associated_pulls: Sequence[dict[str, Any]] = (),
    changed_files: Sequence[str] = (),
    existing_commit_tags: Sequence[str] = (),
    expected_workflow: str = "CI",
    expected_branch: str = "main",
) -> ReleaseDecision:
    """Pure, deterministic eligibility check for automatic and manual releases."""
    if event_name == "workflow_run":
        if not workflow_run:
            return ReleaseDecision(False, "", "missing workflow_run payload")
        wf_name = workflow_run.get("name", "")
        wf_repo = (workflow_run.get("head_repository") or {}).get("full_name", "")
        wf_branch = workflow_run.get("head_branch", "")
        wf_event = workflow_run.get("event", "")
        wf_status = workflow_run.get("status", "")
        wf_conclusion = workflow_run.get("conclusion", "")
        target_sha = str(workflow_run.get("head_sha") or "").lower()

        if wf_name != expected_workflow:
            return ReleaseDecision(
                False, "", f"originating workflow '{wf_name}' != '{expected_workflow}'"
            )
        if wf_repo != repository:
            return ReleaseDecision(
                False, "", f"originating repo '{wf_repo}' != '{repository}'"
            )
        if wf_branch != expected_branch:
            return ReleaseDecision(
                False, "", f"originating branch '{wf_branch}' != '{expected_branch}'"
            )
        if wf_event != "push":
            return ReleaseDecision(
                False, "", f"originating event '{wf_event}' != 'push'"
            )
        if wf_status != "completed" or wf_conclusion != "success":
            return ReleaseDecision(
                False,
                "",
                f"CI not completed+success (status='{wf_status}', conclusion='{wf_conclusion}')",
            )
        if not SHA40_RE.match(target_sha):
            return ReleaseDecision(False, "", f"invalid commit SHA '{target_sha}'")
        if not has_merged_pr_to_main(associated_pulls, expected_branch=expected_branch):
            return ReleaseDecision(
                False,
                target_sha,
                f"no merged pull request targeting '{expected_branch}' for {target_sha}",
            )
        if any(SEMVER_TAG_RE.match(t) for t in existing_commit_tags):
            return ReleaseDecision(
                False,
                target_sha,
                f"commit {target_sha} already has release tag(s): {list(existing_commit_tags)}",
            )
        if changed_files and not any(is_releasable_path(p) for p in changed_files):
            return ReleaseDecision(
                False,
                target_sha,
                "workflow-only change (no releasable paths modified)",
            )
        return ReleaseDecision(
            True,
            target_sha,
            f"eligible automatic release for CI-verified merged PR commit {target_sha}",
        )

    if event_name == "workflow_dispatch":
        target_sha = dispatch_sha.strip().lower()
        if not SHA40_RE.match(target_sha):
            return ReleaseDecision(
                False, "", f"invalid dispatch commit SHA '{dispatch_sha}'"
            )
        if not commit_on_main:
            return ReleaseDecision(
                False,
                target_sha,
                f"commit {target_sha} is not an ancestor of '{expected_branch}'",
            )
        if not has_successful_main_ci(
            ci_runs,
            repository=repository,
            target_sha=target_sha,
            expected_workflow=expected_workflow,
            expected_branch=expected_branch,
        ):
            return ReleaseDecision(
                False,
                target_sha,
                f"no completed successful main-push '{expected_workflow}' run for {target_sha}",
            )
        if any(SEMVER_TAG_RE.match(t) for t in existing_commit_tags):
            return ReleaseDecision(
                False,
                target_sha,
                f"commit {target_sha} already has release tag(s): {list(existing_commit_tags)}",
            )
        return ReleaseDecision(
            True,
            target_sha,
            f"eligible manual release for CI-verified main commit {target_sha}",
        )

    return ReleaseDecision(False, "", f"unsupported trigger event '{event_name}'")


def resolve_release_tag(
    *,
    input_version: str,
    cmake_lists_text: str,
    existing_tags: Sequence[str],
) -> tuple[bool, str, str]:
    """Resolve release tag, returning (ok, tag, error_message)."""
    existing_set = set(existing_tags)
    raw = input_version.strip()
    if raw:
        tag = raw if raw.startswith("v") else f"v{raw}"
        if not SEMVER_TAG_RE.match(tag):
            return False, "", f"invalid SemVer tag '{tag}'"
        if tag in existing_set:
            return False, "", f"tag '{tag}' already exists"
        return True, tag, ""

    match = CMAKE_VER_RE.search(cmake_lists_text)
    if match:
        cmake_tag = f"v{match.group(1)}"
        if cmake_tag not in existing_set:
            return True, cmake_tag, ""

    semver_tags: list[tuple[tuple[int, int, int], str]] = []
    for t in existing_tags:
        m = re.match(r"^v([0-9]+)\.([0-9]+)\.([0-9]+)$", t)
        if m:
            semver_tags.append(((int(m.group(1)), int(m.group(2)), int(m.group(3))), t))
    if not semver_tags:
        return True, "v0.1.0", ""
    semver_tags.sort()
    major, minor, patch = semver_tags[-1][0]
    candidate = f"v{major}.{minor}.{patch + 1}"
    if candidate in existing_set:
        return False, "", f"resolved tag '{candidate}' already exists"
    return True, candidate, ""


def _gh_api_json(endpoint: str) -> Any:
    out = subprocess.check_output(["gh", "api", endpoint], text=True)
    return json.loads(out)


def _git_lines(args: list[str]) -> list[str]:
    out = subprocess.check_output(["git", *args], text=True)
    return [line.strip() for line in out.splitlines() if line.strip()]


def _is_ancestor_of_main(sha: str) -> bool:
    rc = subprocess.run(
        ["git", "merge-base", "--is-ancestor", sha, "origin/main"],
        check=False,
    ).returncode
    return rc == 0


def main() -> int:
    event_name = os.environ["EVENT_NAME"]
    repository = os.environ["GITHUB_REPOSITORY"]
    event_path = os.environ["GITHUB_EVENT_PATH"]
    with open(event_path, "r", encoding="utf-8") as fh:
        event_payload = json.load(fh)

    workflow_run: dict[str, Any] | None = None
    dispatch_sha = ""
    commit_on_main = True
    ci_runs: list[dict[str, Any]] = []
    pulls: list[dict[str, Any]] = []
    changed_files: list[str] = []
    existing_commit_tags: list[str] = []

    if event_name == "workflow_run":
        workflow_run = event_payload.get("workflow_run") or {}
        head_sha = str(workflow_run.get("head_sha") or "").lower()
        if SHA40_RE.match(head_sha):
            pulls = _gh_api_json(f"repos/{repository}/commits/{head_sha}/pulls")
            commit_obj = _gh_api_json(f"repos/{repository}/commits/{head_sha}")
            changed_files = [
                f.get("filename", "") for f in (commit_obj.get("files") or [])
            ]
            existing_commit_tags = _git_lines(["tag", "--points-at", head_sha])
    elif event_name == "workflow_dispatch":
        raw_sha = os.environ.get("INPUT_COMMIT_SHA", "").strip()
        if raw_sha:
            dispatch_sha = raw_sha.lower()
        else:
            dispatch_sha = _git_lines(["rev-parse", "origin/main"])[0].lower()
        if SHA40_RE.match(dispatch_sha):
            commit_on_main = _is_ancestor_of_main(dispatch_sha)
            runs_resp = _gh_api_json(
                f"repos/{repository}/actions/runs?head_sha={dispatch_sha}&event=push&branch=main&per_page=50"
            )
            ci_runs = runs_resp.get("workflow_runs") or []
            existing_commit_tags = _git_lines(["tag", "--points-at", dispatch_sha])

    decision = evaluate_release_eligibility(
        event_name=event_name,
        repository=repository,
        workflow_run=workflow_run,
        dispatch_sha=dispatch_sha,
        commit_on_main=commit_on_main,
        ci_runs=ci_runs,
        associated_pulls=pulls,
        changed_files=changed_files,
        existing_commit_tags=existing_commit_tags,
    )

    print(
        f"[release-gate] event={event_name} should_release={str(decision.should_release).lower()} "
        f"target_sha={decision.target_sha or 'none'} reason={decision.reason}"
    )

    gh_output = os.environ.get("GITHUB_OUTPUT")
    if gh_output:
        with open(gh_output, "a", encoding="utf-8") as out:
            out.write(
                f"should_release={'true' if decision.should_release else 'false'}\n"
            )
            out.write(f"target_sha={decision.target_sha}\n")
            out.write(f"reason={decision.reason}\n")

    # Manual workflow_dispatch explicitly requested a release; fail loudly if ineligible.
    if event_name == "workflow_dispatch" and not decision.should_release:
        print(f"ERROR: manual release rejected: {decision.reason}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
