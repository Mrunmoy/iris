#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
"""Deterministic regression tests for tools/release_gate.py."""

from __future__ import annotations

import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import release_gate as rg

VALID_SHA = "ef0d9a3baab3de353bdef78594dd09ac4e1e1f66"
REPO = "Mrunmoy/iris"


def make_workflow_run(**overrides: object) -> dict[str, object]:
    base: dict[str, object] = {
        "name": "CI",
        "head_repository": {"full_name": REPO},
        "head_branch": "main",
        "event": "push",
        "status": "completed",
        "conclusion": "success",
        "head_sha": VALID_SHA,
    }
    base.update(overrides)
    return base


def merged_main_pr() -> list[dict[str, object]]:
    return [{"number": 25, "merged_at": "2026-12-12T22:25:00Z", "base": {"ref": "main"}}]


class ReleaseGateTests(unittest.TestCase):
    def test_workflow_run_valid_merged_pr_allows_release(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_run",
            repository=REPO,
            workflow_run=make_workflow_run(),
            associated_pulls=merged_main_pr(),
            changed_files=["src/drivers/dwc2/dwc2_dcd.cpp"],
        )
        self.assertTrue(d.should_release)
        self.assertEqual(d.target_sha, VALID_SHA)

    def test_rejects_wrong_workflow(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_run",
            repository=REPO,
            workflow_run=make_workflow_run(name="OtherWorkflow"),
            associated_pulls=merged_main_pr(),
            changed_files=["src/usb/packet.cpp"],
        )
        self.assertFalse(d.should_release)

    def test_rejects_fork_repository(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_run",
            repository=REPO,
            workflow_run=make_workflow_run(
                head_repository={"full_name": "attacker/iris"}
            ),
            associated_pulls=merged_main_pr(),
            changed_files=["src/usb/packet.cpp"],
        )
        self.assertFalse(d.should_release)

    def test_rejects_non_main_branch(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_run",
            repository=REPO,
            workflow_run=make_workflow_run(head_branch="feature/x"),
            associated_pulls=merged_main_pr(),
            changed_files=["src/usb/packet.cpp"],
        )
        self.assertFalse(d.should_release)

    def test_rejects_pull_request_event(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_run",
            repository=REPO,
            workflow_run=make_workflow_run(event="pull_request"),
            associated_pulls=merged_main_pr(),
            changed_files=["src/usb/packet.cpp"],
        )
        self.assertFalse(d.should_release)

    def test_rejects_failed_cancelled_or_incomplete_ci(self) -> None:
        for status, conclusion in [
            ("completed", "failure"),
            ("completed", "cancelled"),
            ("completed", "timed_out"),
            ("completed", "skipped"),
            ("completed", "neutral"),
            ("completed", None),
            ("in_progress", None),
            ("queued", None),
        ]:
            with self.subTest(status=status, conclusion=conclusion):
                d = rg.evaluate_release_eligibility(
                    event_name="workflow_run",
                    repository=REPO,
                    workflow_run=make_workflow_run(status=status, conclusion=conclusion),
                    associated_pulls=merged_main_pr(),
                    changed_files=["src/usb/packet.cpp"],
                )
                self.assertFalse(d.should_release)

    def test_rejects_direct_push_without_pr(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_run",
            repository=REPO,
            workflow_run=make_workflow_run(),
            associated_pulls=[],
            changed_files=["src/usb/packet.cpp"],
        )
        self.assertFalse(d.should_release)

    def test_rejects_unmerged_or_non_main_pr(self) -> None:
        for pulls in [
            [{"number": 26, "merged_at": None, "base": {"ref": "main"}}],
            [
                {
                    "number": 27,
                    "merged_at": "2026-12-12T22:25:00Z",
                    "base": {"ref": "develop"},
                }
            ],
        ]:
            with self.subTest(pulls=pulls):
                d = rg.evaluate_release_eligibility(
                    event_name="workflow_run",
                    repository=REPO,
                    workflow_run=make_workflow_run(),
                    associated_pulls=pulls,
                    changed_files=["src/usb/packet.cpp"],
                )
                self.assertFalse(d.should_release)

    def test_rejects_duplicate_commit_already_tagged(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_run",
            repository=REPO,
            workflow_run=make_workflow_run(),
            associated_pulls=merged_main_pr(),
            changed_files=["src/usb/packet.cpp"],
            existing_commit_tags=["v0.2.0"],
        )
        self.assertFalse(d.should_release)

    def test_workflow_only_pr_skips_auto_release(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_run",
            repository=REPO,
            workflow_run=make_workflow_run(),
            associated_pulls=merged_main_pr(),
            changed_files=[
                ".github/workflows/release.yml",
                ".github/workflows/ci.yml",
                "tools/release_gate.py",
                "tools/test_release_gate.py",
            ],
        )
        self.assertFalse(d.should_release)
        self.assertIn("workflow-only", d.reason)

    def test_manual_dispatch_allows_ci_verified_exact_sha(self) -> None:
        d = rg.evaluate_release_eligibility(
            event_name="workflow_dispatch",
            repository=REPO,
            dispatch_sha=VALID_SHA,
            commit_on_main=True,
            ci_runs=[make_workflow_run()],
        )
        self.assertTrue(d.should_release)
        self.assertEqual(d.target_sha, VALID_SHA)

    def test_manual_dispatch_rejects_missing_or_failed_or_pr_ci(self) -> None:
        for runs in [
            [],
            [make_workflow_run(conclusion="failure")],
            [make_workflow_run(conclusion="cancelled")],
            [make_workflow_run(status="in_progress", conclusion=None)],
            [make_workflow_run(event="pull_request")],
            [make_workflow_run(head_sha="0" * 40)],
        ]:
            with self.subTest(runs=runs):
                d = rg.evaluate_release_eligibility(
                    event_name="workflow_dispatch",
                    repository=REPO,
                    dispatch_sha=VALID_SHA,
                    commit_on_main=True,
                    ci_runs=runs,
                )
                self.assertFalse(d.should_release)

    def test_manual_dispatch_rejects_non_main_or_duplicate_commit(self) -> None:
        d_non_main = rg.evaluate_release_eligibility(
            event_name="workflow_dispatch",
            repository=REPO,
            dispatch_sha=VALID_SHA,
            commit_on_main=False,
            ci_runs=[make_workflow_run()],
        )
        self.assertFalse(d_non_main.should_release)

        d_dup = rg.evaluate_release_eligibility(
            event_name="workflow_dispatch",
            repository=REPO,
            dispatch_sha=VALID_SHA,
            commit_on_main=True,
            ci_runs=[make_workflow_run()],
            existing_commit_tags=["v0.2.0"],
        )
        self.assertFalse(d_dup.should_release)

    def test_version_resolution_preserves_cmake_and_patch_bump(self) -> None:
        ok, tag, err = rg.resolve_release_tag(
            input_version="",
            cmake_lists_text="project(iris\n    VERSION 0.2.0\n)",
            existing_tags=["v0.1.7"],
        )
        self.assertTrue(ok, err)
        self.assertEqual(tag, "v0.2.0")

        ok2, tag2, err2 = rg.resolve_release_tag(
            input_version="",
            cmake_lists_text="project(iris\n    VERSION 0.2.0\n)",
            existing_tags=["v0.1.7", "v0.2.0"],
        )
        self.assertTrue(ok2, err2)
        self.assertEqual(tag2, "v0.2.1")

        ok3, _, _ = rg.resolve_release_tag(
            input_version="v0.2.0",
            cmake_lists_text="project(iris\n    VERSION 0.2.0\n)",
            existing_tags=["v0.2.0"],
        )
        self.assertFalse(ok3)


if __name__ == "__main__":
    unittest.main()
