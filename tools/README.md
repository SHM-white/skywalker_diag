# Offline diagnostics

Run these examples from the repository root with Python 3.9 or newer.

## Quick reference

| Tool | Purpose | Standard output | File exports |
| --- | --- | --- | --- |
| `diag_gate.py` | Combine CI checks into a PASS, WARN or FAIL result | Markdown or `--json` | `--md-out`, `--json-out` |
| `sirin_audit.py` | Check protocol parity and summarize linker map footprints | Text or `--json` | `--md-out` for `parity` or `footprint` |
| `sl2_inspect.py` | Check recording metadata and list files and sizes | `--json` | `--md-out` |
| `batch_quality_report.py` | Analyze recordings or compare saved batches | Markdown | `--json-out`, `--md-out` (also with `--diff`) |
| `telemetry_anomaly_report.py` | Score saved reports and flag anomalies | Markdown | `--md-out` |
| `can_bus_budget.py` | Estimate classic CAN load and check frame deadlines | Text or `--json` | `--md-out` |
| `imu_drift_audit.py` | Measure IMU noise, drift and Allan deviation | Text or `--json` | `--md-out` (UTF-8 text) |
| `motor_thermal_budget.py` | Estimate winding temperatures and threshold crossings | Text or `--json` | `--md-out` |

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
  Add `--md-out <PATH>` to `parity` or `footprint` to save a Markdown report
  while keeping text or `--json` output on stdout.
  Run its bundled fixtures with `python3 tools/sirin_audit.py --self-test`.
- `sl2_inspect.py` checks recording metadata and lists files and sizes.
  Run `python3 tools/sl2_inspect.py recordings/ --json`.
  Add `--md-out <PATH>` to save Markdown while keeping JSON on stdout.
- `batch_quality_report.py` runs the offline analyzer on each recording.
  Use `python3 tools/batch_quality_report.py recordings/ --json-out batch.json`.
  Add `--md-out <PATH>` to save the printed Markdown report, including for `--diff`.
  The default analyzer is `build-linux/skywalker_diag`. Override it with
  `--analyzer PATH` or compare saved batches with `--diff before.json after.json`.
- `telemetry_anomaly_report.py` scores saved reports and highlights anomalies.
  Run `python3 tools/telemetry_anomaly_report.py batch.json --baseline previous.json`
  or omit the baseline for a single batch.
  Add `--md-out <PATH>` to save a copy of the Markdown report printed to stdout.

## CAN bus budget

`tools/can_bus_budget.py` estimates worst-case stuffed classic CAN load and
Tindell response times for periodic frames. Supply a JSON array in `schedule.json`.

```json
[
  {"name": "gimbal", "id": 256, "dlc": 8, "hz": 1000},
  {"name": "chassis", "id": 512, "dlc": 8, "hz": 500, "deadline_ms": 1}
]
```

```sh
python3 tools/can_bus_budget.py --schedule schedule.json --bitrate 1000000 --max-util 70 --json  # Optional: --md-out <PATH>
python3 -m unittest discover -s tools -p 'test_can_bus_budget.py'
```

IDs must be unique. Set `"extended": true` for 29-bit IDs. Deadlines default
to one period. The model uses lower numeric IDs first, one bit time of
arbitration margin and no release jitter. It covers classic frames with 0–8
data bytes, including on CAN-FD buses. It does not model CAN-FD data frames.
An unbounded wait appears as `null` in `wcrt_ms`. Omit `--json` for text.
Exit status is 0 when load is within budget and all deadlines are met, or 1
for excess load, missed deadlines or invalid schedule data.

## IMU drift audit

`tools/imu_drift_audit.py` reports stationary noise statistics, a least-squares
drift fit and overlapping Allan deviation for one uniformly sampled IMU channel.
The CSV defaults to `time_s,value`. Use increasing timestamps in seconds or
supply `--rate-hz` when the time column is absent. Use `--md-out <PATH>` to
save the UTF-8 text report while keeping text or `--json` output on stdout.

```sh
python3 tools/imu_drift_audit.py --csv imu.csv --time-col time_s --value-col gyro_z --max-drift 0.01 --max-rms 0.1 --json
python3 -m unittest discover -s tools -p 'test_imu_drift_audit.py'
```

`--max-drift` limits the absolute slope in channel units per second.
`--max-rms` limits raw RMS including bias. Both limits are optional.
Exit status is 0 on pass or 1 for an exceeded limit or invalid CSV.

## Motor thermal budget

`tools/motor_thermal_budget.py` estimates winding temperature from ambient
using an exact first-order thermal step. The CLI distributes peak current
evenly across 0.1 s samples, rounding duration and peak count to whole samples.
`--duty` is a fraction from 0 to 1. Supply winding resistance in ohms,
thermal resistance in K/W and thermal capacitance in J/K.

```sh
python3 tools/motor_thermal_budget.py --peak-a 8 --idle-a 2 --duty 0.35 --duration 60 --resistance 0.5 --r-th 4 --c-th 5 --ambient 25 --derate 100 --max-temp 125 --json  # Optionally add --md-out <PATH> to save a Markdown report
python3 -m unittest discover -s tools -p 'test_motor_thermal_budget.py'
```

The report includes peak, final and RMS-based steady-state temperatures,
RMS current and first threshold crossings in seconds (`null` if unreached).
Exit status is 1 if the winding ever reaches the maximum temperature, otherwise
0 for a valid profile. Omit `--json` for text.

## Tests

```sh
python3 -m unittest discover -s tools -p "test_*.py"
```
