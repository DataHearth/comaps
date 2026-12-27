#!/usr/bin/env bash
# Merges upstream's main into the checked out main without committing. Conflicts stay in the files for Claude.
# An open sync pull request is redone from main, unless it is up to date or someone else committed to it.
set -euo pipefail

work=$RUNNER_TEMP/sync-upstream
mkdir -p "$work"
# Claude can edit everything in the checkout, these scripts included.
cp .github/sync-upstream/* "$work/"

git config core.quotePath false
base=$(git rev-parse HEAD)
git fetch --quiet --no-tags "$UPSTREAM_URL" main
upstream=$(git rev-parse FETCH_HEAD)

skip() {
  echo "$1" | tee -a "$GITHUB_STEP_SUMMARY"
  echo "state=skipped" >>"$GITHUB_OUTPUT"
  exit 0
}

if git merge-base --is-ancestor "$upstream" "$base"; then
  skip "main already contains upstream's $upstream."
fi
if [ -n "$OPEN_PR" ]; then
  git fetch --quiet --no-tags origin "$SYNC_BRANCH"
  previous=$(git rev-parse FETCH_HEAD)
  if git merge-base --is-ancestor "$upstream" "$previous" && git merge-tree --write-tree "$base" "$previous" >/dev/null; then
    skip "Pull request #$OPEN_PR is up to date."
  fi
  if [ "$(git log --format=%ce "$previous" --not "$base" "$upstream")" != "$BOT_EMAIL" ]; then
    echo "::warning::Pull request #$OPEN_PR was not updated"
    skip "Pull request #$OPEN_PR has commits of someone else, which an update would lose: merge it or close it."
  fi
  git update-ref refs/sync/previous "$previous"
fi

code=0
git merge --no-commit --no-ff "$upstream" || code=$?
if [ "$code" -gt 1 ] || ! git rev-parse --quiet --verify MERGE_HEAD >/dev/null; then
  echo "::error::git merge failed before producing a merge"
  exit 1
fi

# The checks run the branch's own version of the workflows, which can read the repository's secrets.
rm -rf .github
git archive "$base" .github | tar -x
git add -A .github

git diff --name-only --diff-filter=U >"$work/conflicts.txt"
echo "$base" >"$work/base"
echo "$upstream" >"$work/upstream"
index=$(git rev-parse --git-path index)
cp "$index" "$work/index"
GIT_INDEX_FILE=$work/index git add -A
GIT_INDEX_FILE=$work/index git write-tree >"$work/tree-before-claude"

echo "Conflicts:"
cat "$work/conflicts.txt"
echo "state=merged" >>"$GITHUB_OUTPUT"
