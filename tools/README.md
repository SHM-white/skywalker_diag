# Offline diagnostics

Run these examples from the repository root with Python 3.9 or newer.

## CI gate

```sh
python3 tools/diag_gate.py --run-sirin-self-test \
  --recordings recordings/ --quality-reports batch.json \
  --min-score 85 --strict --json --md-out gate.md --json-out gate.json
```

Select at least one check. Both path options accept multiple inputs.
`--recordings` accepts `SL2_*` directories or their immediate parents.
`--quality-reports` accepts v1 quality reports, lists, batch JSON files, or
directories of JSON reports. Keep gate outputs outside the input directories.
The gate only writes explicitly requested reports.

Markdown goes to stdout by default. Use `--json` for machine-readable output.
Both formats include overall counts and results grouped by check.

| Status | Meaning | Exit | With `--strict` |
| --- | --- | --- | --- |
| PASS | All selected checks passed without findings | 0 | 0 |
| WARN | Recording warnings, noncritical anomalies, or a WARN grade | 0 | 1 |
| FAIL | Failed self-test, input errors, critical anomalies including CRC errors, FAIL grade, or score below `--min-score` | 1 | 1 |

The minimum score defaults to 0 and accepts 0–100. Errors take precedence
over warnings. Strict mode preserves the reported status.

## Individual tools

- `sirin_audit.py` checks protocol parity and summarizes linker map footprints.
  Run its bundled fixtures with `python3 tools/sirin_audit.py --self-test`.
- `sl2_inspect.py` checks recording metadata and lists files and sizes.
  Run `python3 tools/sl2_inspect.py recordings/ --json`.
- `batch_quality_report.py` runs the offline analyzer on each recording.
  Use `python3 tools/batch_quality_report.py recordings/ --json-out batch.json`.
  The default analyzer is `build-linux/skywalker_diag`. Override it with
  `--analyzer PATH` or compare saved batches with `--diff before.json after.json`.
- `telemetry_anomaly_report.py` scores saved reports and highlights anomalies.
  Run `python3 tools/telemetry_anomaly_report.py batch.json --baseline previous.json`
  or omit the baseline for a single batch.

## Tests

```sh
python3 -m unittest discover -s tools -p "test_*.py"
```
