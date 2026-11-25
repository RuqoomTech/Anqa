# Anqa (عنقاء)

The phoenix for your games. Native console games on Android through static
recompilation, from the player's own dumps.

This is the starter kit. It holds the rules, plan, decisions, branding and tester
documents. The code is created phase by phase with Claude Code, starting with Phase 0.

## Start here

1. Hash your discs (needs Python 3), every file of the dump: the .cue and every .bin track,
   since the music is on the audio tracks:
   `python3 tools/hash_dump.py "path/to/Ridge Racer (USA)"/*.cue "path/to/Ridge Racer (USA)"/*.bin`
   Keep the output. Game manifests pin exact releases by these hashes.
2. Create a private GitHub repo and push this folder as the first commit.
3. Open Claude Code in the repo root. It reads `CLAUDE.md` automatically.
4. Paste the Phase 0 prompt from `docs/PLAN.md` and review the plan it proposes
   before approving it.

## What is where

| Path | Contents |
| --- | --- |
| `CLAUDE.md` | Rules every Claude Code session follows |
| `docs/PLAN.md` | Decisions, phases, tasks, prompts and done criteria |
| `docs/architecture.md` | Layers, plugin ABI, manifest format, cross-console rules |
| `docs/decisions/` | ADRs 0001 to 0005, plus a template |
| `manifests/_template.toml` | Game manifest template |
| `branding/` | Icon (SVG), Play Store icon (512 px), Android adaptive icon resources |
| `testers/` | Tester agreement, dumping guide outline, bug report template |
| `tools/hash_dump.py` | Hashes disc images for manifests |

The live version of the plan is the Claude doc "Anqa (عنقاء) — Claude Code Work Plan".
If the two differ, update `docs/PLAN.md` from the doc.
