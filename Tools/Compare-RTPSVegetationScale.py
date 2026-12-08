"""Merge S13 play reports and Unreal CSV profiler output into one JSON comparison."""

import argparse
import csv
import json
import math
import statistics
from pathlib import Path


def read_run(report_path, csv_path):
    observed = json.loads(report_path.read_text(encoding="utf-8-sig"))
    frame_counters = ("GameThreadTime", "RenderThreadTime", "GPUTime")
    with csv_path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        assert reader.fieldnames and all(k in reader.fieldnames for k in frame_counters), f"Missing frame counters in {csv_path}"
        values = {key: [] for key in frame_counters}
        for row in reader:
            try:
                frame = {key: float(row[key]) for key in frame_counters}
            except (ValueError, TypeError):
                continue
            if all(value > 0.0 and math.isfinite(value) for value in frame.values()):
                for key, value in frame.items():
                    values[key].append(value)
    timings = {}
    for key, samples in values.items():
        ordered = sorted(samples)
        assert ordered, f"No valid {key} data in {csv_path}"
        timings[key] = {"samples": len(ordered), "median_ms": statistics.median(ordered),
                        "p95_ms": ordered[math.ceil(len(ordered) * 0.95) - 1]}
    return {"runtime": observed, "profile": timings, "report_path": str(report_path), "csv_path": str(csv_path)}


def main():
    args = argparse.ArgumentParser(description=__doc__)
    for name in ("before_report", "before_csv", "after_report", "after_csv", "output"):
        args.add_argument(name, type=Path)
    paths = args.parse_args()
    result = {"result": "FAIL", "stage": "read_profiles"}
    try:
        before = read_run(paths.before_report, paths.before_csv)
        after = read_run(paths.after_report, paths.after_csv)
        result.update(stage="compare_workload", before=before, after=after)
        old, new = before["runtime"], after["runtime"]
        assert old["result"] == new["result"] == "PASS", "A runtime workload failed"
        assert old["cut_instances"] == new["cut_instances"]
        assert old["repeat_cut_instances"] == new["repeat_cut_instances"] == 0
        assert old["ignition_inputs"] == new["ignition_inputs"], "Initial fire loads differ"
        assert old["profile_seconds"] == new["profile_seconds"]
        assert old["max_burning"] == new["max_burning"]
        assert new["cut_niagara_pieces"] < old["cut_niagara_pieces"]
        assert 0 < new["max_fire_components"] < old["max_fire_components"]
        assert new["restore"]["cut_root_removed_again"]
        assert new["restore"]["burnt_root_removed_again"] and new["restore"]["burnt_cell_instances"] == 0
        assert new["restore"]["normal_grass_scorch"] == 1
        assert new["restore"]["normal_instances_before"] == new["restore"]["normal_instances_regenerated"]
        measurements = {
            "cut_ms": (old["cut_ms"], new["cut_ms"]),
            "repeat_cut_ms": (old["repeat_cut_ms"], new["repeat_cut_ms"]),
            "grid_query_p95_ms": (old["grid_query"]["p95_ms"], new["grid_query"]["p95_ms"]),
            "cut_niagara_pieces": (old["cut_niagara_pieces"], new["cut_niagara_pieces"]),
            "max_fire_components": (old["max_fire_components"], new["max_fire_components"]),
        }
        for name in before["profile"]:
            measurements[f"{name}_p95_ms"] = (before["profile"][name]["p95_ms"], after["profile"][name]["p95_ms"])
        result["comparison"] = {
            name: {"before": old_value, "after": new_value, "change_percent": 100 * (new_value / old_value - 1)}
            for name, (old_value, new_value) in measurements.items()
        }
        result.update(result="PASS", stage="complete")
    except (AssertionError, OSError, ValueError, KeyError) as error:
        result["error"] = str(error)
    paths.output.write_text(json.dumps(result, indent=2), encoding="utf-8")
    return 0 if result["result"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
