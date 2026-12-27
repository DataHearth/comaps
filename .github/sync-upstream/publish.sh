#!/usr/bin/env bash
# Checks the merge made by the other job, pushes it to its own branch, then opens or updates the pull request and starts
# its checks. This job holds a token that can write to the repository: it must never run anything that comes from the
# merge.
set -euo pipefail

in=$1
upstream=$(cat "$in/upstream")
main=$(git rev-parse HEAD)

fail() {
  echo "::error::$1"
  exit 1
}

git fetch --quiet --no-tags "$UPSTREAM_URL" main
git merge-base --is-ancestor "$upstream" FETCH_HEAD || fail "$upstream is not on upstream's main"
git fetch --quiet --no-tags "$in/merge.bundle" HEAD
merge=$(git rev-parse FETCH_HEAD)

read -r first second extra < <(git show --no-patch --format=%P "$merge") || true
[ -z "$extra" ] && [ "$second" = "$upstream" ] || fail "$merge is not a merge of $upstream"
git merge-base --is-ancestor "$first" "$main" || fail "$merge does not start from main"
git diff --quiet "$first" "$merge" -- .github || fail "$merge changes .github"

gh auth setup-git
pr=$(gh pr list --state open --head "$SYNC_BRANCH" --json number,isCrossRepository \
  --jq 'map(select(.isCrossRepository | not))[0].number // empty')
previous=$(git ls-remote origin "refs/heads/$SYNC_BRANCH" | cut -f1)
if [ -n "$pr" ]; then
  git fetch --quiet --no-tags origin "$previous"
  [ "$(git log --format=%ce "$previous" --not "$main" "$upstream")" = "$BOT_EMAIL" ] ||
    fail "pull request #$pr has commits of someone else"
fi
git push --force-with-lease="refs/heads/$SYNC_BRANCH:$previous" origin "$merge:refs/heads/$SYNC_BRANCH"

state=$(cat "$in/state")
if [ -n "$pr" ]; then
  gh api --silent --method PATCH "repos/$GITHUB_REPOSITORY/pulls/$pr" \
    --raw-field title="$(cat "$in/title")" --field body=@"$in/body.md"
  if [ "$state" = ready ]; then gh pr ready "$pr"; else gh pr ready "$pr" --undo; fi
else
  draft=()
  [ "$state" = ready ] || draft=(--draft)
  gh pr create --base main --head "$SYNC_BRANCH" --title "$(cat "$in/title")" --body-file "$in/body.md" "${draft[@]}"
fi

# What this token pushes starts no workflow by itself, except when asked for by name.
# Each one then replaces its pending status with its result.
start_check() {
  gh api --silent "repos/$GITHUB_REPOSITORY/statuses/$merge" --raw-field state=pending --raw-field context="$1"
  gh workflow run "$2" --ref "$SYNC_BRANCH"
}
start_check "Linux Check" linux-check.yaml
start_check "Android Check" android-check.yaml
