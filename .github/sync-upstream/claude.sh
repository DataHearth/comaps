#!/usr/bin/env bash
# Lets Claude resolve and review the merge in the current checkout. Its answer goes to $RUNNER_TEMP/sync-upstream/report.
#
# No key is stored: the CLI trades the job's GitHub OIDC token for a short-lived one through a federation rule. It is
# the CLI and not anthropics/claude-code-action because the monthly API credits do not cover runs the action starts.
set -euo pipefail

work=$RUNNER_TEMP/sync-upstream
curl -fsSL https://claude.ai/install.sh | bash -s "$CLAUDE_CODE_VERSION"

# The CLI reads the file again each time it renews its own token, and GitHub's lasts about five minutes.
identity_token() {
  curl -fsS -H "Authorization: Bearer $ACTIONS_ID_TOKEN_REQUEST_TOKEN" \
    "$ACTIONS_ID_TOKEN_REQUEST_URL&audience=https://api.anthropic.com" |
    jq -er .value >"$ANTHROPIC_IDENTITY_TOKEN_FILE.new"
  mv "$ANTHROPIC_IDENTITY_TOKEN_FILE.new" "$ANTHROPIC_IDENTITY_TOKEN_FILE"
}
tokens=$(dirname "$ANTHROPIC_IDENTITY_TOKEN_FILE")
mkdir -m 700 "$tokens"
umask 077
identity_token
while sleep 240; do
  identity_token || echo "::warning::could not refresh the GitHub OIDC token"
done &
trap 'kill $!; rm -rf "$tokens"' EXIT

schema='{
  "type": "object",
  "additionalProperties": false,
  "required": ["title", "description", "ready"],
  "properties": {
    "title": {"type": "string"},
    "description": {"type": "string"},
    "ready": {"type": "boolean"}
  }
}'
allowed='Read(./**),Edit(./**),Glob,Grep,Bash(git status:*),Bash(git log:*),Bash(git show:*),Bash(git diff:*)'
allowed+=',Bash(git blame:*),Bash(git ls-files:*),Bash(git rm:*)'

# Only the user's settings: the merged tree could bring its own hooks.
env -u ACTIONS_ID_TOKEN_REQUEST_TOKEN -u ACTIONS_ID_TOKEN_REQUEST_URL \
  "$HOME/.local/bin/claude" -p --output-format json \
  --model "$CLAUDE_MODEL" \
  --effort "$CLAUDE_EFFORT" \
  --max-turns 200 \
  --permission-mode dontAsk \
  --setting-sources user \
  --strict-mcp-config \
  --allowedTools "$allowed" \
  --disallowedTools "Bash(git diff *--no-index*),WebFetch,WebSearch" \
  --json-schema "$schema" <"$work/prompt.md" >"$work/claude.json" || {
  jq '{subtype, result, num_turns}' "$work/claude.json" || true
  echo "::error::Claude failed"
  exit 1
}
jq '{subtype, num_turns, total_cost_usd, refused: [.permission_denials[]?.tool_name]}' "$work/claude.json"
jq -e .structured_output "$work/claude.json" >"$work/report"
