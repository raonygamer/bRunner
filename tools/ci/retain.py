"""Retire superseded build artifacts after the replacement has been verified."""

import json
import os
import subprocess
import time

NATIVE = {"native-linux", "native-windows", "native-android"}


def superseded(current, runs, artifacts):
    """Limit cleanup to completed, older pushes from the same branch and workflow."""
    if current["event"] != "push" or current["head_branch"] not in {"main", "dev"}:
        return []
    expected = NATIVE | ({"release"} if current["head_branch"] == "main" else set())
    uploaded = {art["name"] for art in artifacts
                if not art["expired"] and art["workflow_run"]["id"] == current["id"]}
    if not expected <= uploaded:
        return []
    older = {run["id"] for run in runs
             if run["workflow_id"] == current["workflow_id"]
             and run["head_branch"] == current["head_branch"]
             and run["event"] == "push" and run["status"] == "completed"
             and run["run_number"] < current["run_number"]}
    return [art["id"] for art in artifacts
            if art["name"] in expected and not art["expired"] and art["workflow_run"]["id"] in older]


def pages(url, key):
    result = subprocess.check_output(["gh", "api", "--paginate", "--slurp", url])
    return [entry for page in json.loads(result) for entry in page[key]]


def main():
    root = f"repos/{os.environ['GITHUB_REPOSITORY']}/actions"
    current = json.loads(subprocess.check_output(["gh", "api", f"{root}/runs/{os.environ['GITHUB_RUN_ID']}"]))
    if current["head_branch"] not in {"main", "dev"} or current["event"] != "push":
        return
    artifacts = pages(f"{root}/artifacts?per_page=100", "artifacts")
    # Avoid scanning old run history. Only builds with a still-live artifact can be retired.
    remaining = {a["workflow_run"]["id"] for a in artifacts
                 if a["workflow_run"]["head_branch"] == current["head_branch"]
                 and a["name"] in NATIVE | {"release"} and not a["expired"]}
    if len(remaining) < 2:
        return
    url = f"{root}/workflows/{current['workflow_id']}/runs?event=push&branch={current['head_branch']}&per_page=100"
    runs = []
    page = 1
    while remaining:
        group = json.loads(subprocess.check_output(["gh", "api", f"{url}&page={page}"]))["workflow_runs"]
        runs.extend(group)
        remaining.difference_update(r["id"] for r in group)
        if len(group) < 100:
            break
        page += 1
    for artifact in superseded(current, runs, artifacts):
        print(f"Removing superseded Actions artifact {artifact}")
        result = subprocess.run(["gh", "api", "--method", "DELETE", f"{root}/artifacts/{artifact}"],
                                capture_output=True, text=True)
        if result.returncode and "HTTP 404" not in result.stderr:
            result.check_returncode()
        time.sleep(1)


if __name__ == "__main__":
    main()
