# What changed compared with legacy project stages

| Legacy component | Old meaning | Target meaning | Required change |
|---|---|---|---|
| Stage 1 Flow Check | directional 5-tuple, verified XDP parser | canonical endpoint ordering, bidirectional flow | reuse parser, redesign key/state |
| Stage 2A Audit | 436 source CSV, 21.44 M records | same raw capture set | preserve evidence |
| Stage 2B Normalize | preserve all 21.44 M records with flags | team's filtered and de-duplicated 9,923,028 records | do not compare population counts directly |
| Stage 2C | IP pair grouping and first 25 packets, 30s idle heuristic | IP:Port + TCP/UDP, all non-overlap windows, N=8..128 | replace extractor ABI |
| Stage 2D | RF26 model on previous window semantics | model team's own training pipeline, `feat20` | no model work required |
| Stage 2E | robustness of RF26 and CSV label assumptions | team studies traffic patterns and application-vs-service | retain only as research reference |
| Previous XDP v5 | output RF44 fixed-25 fields | sequence of len/iat/dir, N adjustable | replace window map ABI and exporter |

## Source document caveats

- `fil_data1.md` documents a flow-wise train/test split, superseded by file-wise split in `fil_summary1.md` (2026-10-22). Model team's 431 split files vs 436 inputs remains unexplained, not a blocker for collector code.
- Original CSV pipeline chooses `packet_length` when it exists, otherwise `Length`; online XDP length needs side-by-side measurement at matching capture hook.
- Direction prefix policy is textual IP prefix, not complete RFC1918 CIDR semantics.
- Online terminal full flow packet count cannot be sent in an immediate window record.
- No online idle/active timeout values confirmed in the documents.
- Latest `feat20` full source (`common/pattern_features.py`) has not been supplied; do not invent 16 statistical formulas.
