#!/usr/bin/env bash
# Commits the merge once Claude is done, and writes what the publish job needs into $RUNNER_TEMP/sync-upstream/out.
set -euo pipefail

work=$RUNNER_TEMP/sync-upstream
out=$work/out
mkdir -p "$out"
base=$(cat "$work/base")
upstream=$(cat "$work/upstream")
short=${upstream:0:10}

fail() {
  echo "::error::$1"
  exit 1
}

jq -se '.[0] | (.title | test("\\S")) and (.description | test("\\S"))' "$work/report" >/dev/null ||
  fail "Claude did not write the pull request"

while IFS= read -r file; do
  if [ -f "$file" ] && grep -nE '^(<{7}|\|{7}|>{7})( |$)' "$file"; then
    fail "$file still has conflict markers"
  fi
done <"$work/conflicts.txt"

git add -A
[ -z "$(git ls-files --unmerged)" ] || fail "some conflicts cannot be resolved by editing files: $(git ls-files --unmerged)"
git diff --cached --quiet "$base" -- .github || fail ".github was modified"
git commit --quiet --no-verify -m "[repo] Merge upstream CoMaps main ($short)"

# In a pull request body, a name or a number from Codeberg would notify or link to someone unrelated on GitHub.
defuse() {
  sed -E $'s/@([[:alnum:]])/@\u200b\\1/g; s/#([0-9])/#\u200b\\1/g'
}
list_files() {
  sed 's/.*/- `&`/'
}

git diff --name-only "$(cat "$work/tree-before-claude")" "HEAD^{tree}" >"$work/touched.txt"
jq -r '.title | gsub("\\s+"; " ") | .[:120]' "$work/report" | defuse >"$out/title"
{
  jq -r '.description' "$work/report"
  echo
  echo "---"
  echo
  echo "**À intégrer avec « Create a merge commit ».** « Squash » et « Rebase » perdent le lien avec CoMaps, et la fusion"
  echo "suivante reprendrait tout depuis le début."
  echo
  echo "<details><summary>Fichiers modifiés par Claude</summary>"
  echo
  if [ -s "$work/touched.txt" ]; then list_files <"$work/touched.txt"; else echo "Aucun."; fi
  echo
  echo "</details>"
  echo
  echo "<details><summary>Commits de CoMaps jusqu'à $short ($(git rev-list --count --no-merges "$base..$upstream"))</summary>"
  echo
  git log --no-merges --max-count=300 --format='- %h %s' "$base..$upstream"
  echo
  echo "</details>"
} | defuse >"$out/body.md"

jq -r 'if .ready then "ready" else "draft" end' "$work/report" >"$out/state"
echo "$upstream" >"$out/upstream"
git bundle create --quiet "$out/merge.bundle" HEAD "^$base" "^$upstream"

{ echo "# $(cat "$out/title")"; echo; cat "$out/body.md"; } >>"$GITHUB_STEP_SUMMARY"
