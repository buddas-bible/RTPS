"""Verify authored PCG grass data on real Landscape components in BezierGrassTest."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u
import sys
sys.path.insert(0, str(Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())) / "Tools"))
try:
    from RTPSGrassFireProbe import build_probe, read_state
finally:
    sys.path.pop(0)



folder = Path(os.environ["RTPS_PCG_GRASS_DATA_TEST_DIR"])
verify_landscape = os.environ.get("RTPS_VERIFY_LANDSCAPE_GRASS") == "1"
verify_boundaries = verify_landscape and os.environ.get("RTPS_VERIFY_GRASS_BOUNDARIES") == "1"
verify_final = verify_boundaries and os.environ.get("RTPS_VERIFY_GRASS_FINAL") == "1"
output = folder / ("S09E-observation.json" if verify_boundaries else
                   "S09D-observation.json" if verify_landscape else "S09-PCG-result.json")
cuts = folder / "cuts.jsonl"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "load_level", "map": "BezierGrassTest",
          "screenshots": False, "cycles": []}
deadline = time.monotonic() + 300


def write():
    pending = output.with_suffix(".tmp")
    pending.write_text(json.dumps(report, indent=2), encoding="utf-8")
    pending.replace(output)


def finish(error=None):
    if error is None:
        report["stage"] = "complete"
    report.update(result="PASS" if error is None else "FAIL", error=error)
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def cell_key(position):
    return math.floor(position.x / 100.0), math.floor(position.y / 100.0)


def xyz(position):
    return [position.x, position.y, position.z]


def center_of(position):
    x, y = cell_key(position)
    return u.Vector((x + 0.5) * 100, (y + 0.5) * 100, position.z)


def grass_components(owner):
    for component in owner.get_components_by_class(u.InstancedStaticMeshComponent):
        mesh = component.get_editor_property("static_mesh")
        if mesh and mesh.get_name() == "SM_Grass" and component.get_instance_count():
            yield component


def roots_in_cell(owner, position):
    x, y = cell_key(position)
    center = u.Vector((x + 0.5) * 100, (y + 0.5) * 100, position.z)
    for component in grass_components(owner):
        for index in component.get_instances_overlapping_sphere(center, 180, True):
            transform = component.get_instance_transform(index, True)
            if cell_key(transform.translation) == (x, y):
                yield component, index, transform


def same_root(owner, root):
    for component, index, transform in roots_in_cell(owner, root):
        if u.MathLibrary.vector_distance(transform.translation, root) < 0.005:
            return component, index, transform
    return None


def baked_weights(data, xy):
    result = data.get_baked_weights(u.IntPoint(*xy))
    if isinstance(result, tuple):
        if not all(value for value in result if isinstance(value, bool)):
            return None
        result = next((value for value in result if isinstance(value, u.RTPSGrassLayerWeights)), None)
    return [result.normal, result.dry] if isinstance(result, u.RTPSGrassLayerWeights) else None


def choose_regions(world, origin, require_unbaked=False):
    regions = []
    for pcg in u.ObjectIterator(u.PCGComponent):
        owner = pcg.get_owner()
        if (pcg.get_world() != world or not isinstance(owner, u.LandscapeProxy)
                or not pcg.get_editor_property("generated")):
            continue
        component = next(grass_components(owner), None)
        if component is None:
            continue
        root = component.get_instance_transform(component.get_instance_count() // 2, True).translation
        regions.append((u.MathLibrary.vector_distance(root, origin), pcg, root))
    assert len(regions) >= 4, f"Need four generated Landscape PCG components, found {len(regions)}"
    regions.sort(key=lambda entry: entry[0])
    # Use separate Landscape proxies. Leave a gap between the two ignition scenarios.
    normal = regions.pop(0)
    dry = max(regions, key=lambda entry: u.MathLibrary.vector_distance(entry[2], normal[2]))
    regions.remove(dry)
    fallback = regions[1]
    if require_unbaked:
        bakes = tuple(data for data in u.ObjectIterator(u.RTPSGrassLandscapeData) if data.get_world() == world)
        fallback = next((entry for entry in regions if all(baked_weights(data, cell_key(entry[2])) is None
                                                          for data in bakes)), None)
        assert fallback is not None, "No generated PCG region outside the actual bake coverage"
    return {name: {"pcg": pcg, "root": root}
            for name, (_, pcg, root) in zip(("normal", "dry", "fallback"), (normal, dry, fallback))}


def prepare_landscape_weights():
    world = editor.get_editor_world()
    regions = choose_regions(world, u.Vector(-185.86, 270.14, 208.0))
    normal, dry = (regions[name]["root"] for name in ("normal", "dry"))
    owner = regions["normal"]["pcg"].get_owner()
    controls = {}
    x, y = cell_key(normal)
    offsets = ((5, 0), (-5, 0), (0, 5), (0, -5), (5, 5), (-5, -5), (5, -5), (-5, 5))
    available = [u.Vector((x + dx + 0.5) * 100, (y + dy + 0.5) * 100, normal.z) for dx, dy in offsets]
    for name in ("tie", "weak", "unpainted"):
        control = next((position for position in available if any(roots_in_cell(owner, position))), None)
        assert control is not None, f"No grass cell for the {name} control"
        controls[name] = control
        available.remove(control)

    positions = {"normal": normal, "dry": dry, **controls}
    if verify_boundaries:
        used = {cell_key(position) for position in positions.values()}
        for dx, dy in ((2, 2), (-4, 2), (2, -3), (-4, -3)):
            left = u.Vector((x + dx + 0.5) * 100, (y + dy + 0.5) * 100, normal.z)
            right = left + u.Vector(100, 0, 0)
            if all(cell_key(position) not in used and any(roots_in_cell(owner, position))
                   for position in (left, right)):
                positions.update(boundary_normal=left, boundary_dry=right)
                break
        assert "boundary_normal" in positions, "No adjacent grass cells for the painted edge"
    all_points = list(positions.values())
    mid = u.Vector((min(p.x for p in all_points) + max(p.x for p in all_points)) * 0.5,
                   (min(p.y for p in all_points) + max(p.y for p in all_points)) * 0.5, normal.z)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    # Leave a strip of the same PCG proxy outside the bake so regeneration is observable there.
    location = mid + u.Vector(300, 0, 0) if verify_final else mid
    data = actors.spawn_actor_from_class(u.RTPSGrassLandscapeData, location)
    assert data, "Unable to place the Landscape data actor"
    data.set_actor_label("S09D Landscape Grass Weights")
    data.set_editor_property("landscape", owner)
    data.set_editor_property("bake_edit_layer", u.Name("RTPS Grass Validation"))
    data.set_editor_property("bake_half_extent", u.Vector2D(max(abs(p.x - mid.x) for p in all_points) + 300,
                                                            max(abs(p.y - mid.y) for p in all_points) + 300))
    paints = {"normal": (255, 0), "dry": (0, 255), "tie": (153, 153), "weak": (76, 102)}
    if verify_boundaries:
        left = positions["boundary_normal"]
        overlap = actors.spawn_actor_from_class(u.RTPSGrassLandscapeData, left)
        assert overlap, "Unable to place the overlapping bake"
        overlap.set_actor_label("S09E Landscape Overlap")
        overlap.set_editor_property("landscape", owner)
        overlap.set_editor_property("bake_edit_layer", u.Name("RTPS Grass Validation"))
        overlap.set_editor_property("bake_half_extent", u.Vector2D(100, 100))
        overlap.set_editor_property("bake_priority", -1)
        assert overlap.paint_validation_weights(left, 0, 204)
        assert overlap.bake_landscape_weights() == 4
        west = left - u.Vector(100, 0, 0)
        east = positions["boundary_dry"]
        bounds = {name: {"center": xyz(position), "weights": baked_weights(overlap, cell_key(position))}
                  for name, position in (("included_min", west), ("middle", left), ("excluded_max", east))}
        report["bake_half_open"] = bounds
        write()
        assert bounds["included_min"]["weights"] is not None and bounds["excluded_max"]["weights"] is None, bounds
        assert abs(bounds["middle"]["weights"][1] - 0.8) < 0.005, bounds
        paints.update(boundary_normal=(255, 0), boundary_dry=(0, 255))
    for name, pair in paints.items():
        center = center_of(positions[name])
        assert data.paint_validation_weights(center, *pair), f"Paint/readback failed for {name} at {xyz(center)}"
    baked = data.bake_landscape_weights()
    assert baked > 0, "Landscape weights were unavailable"
    report["landscape_bake"] = {"cell_count": baked, "source": owner.get_path_name(), "cells": {}}
    for name, position in positions.items():
        x, y = cell_key(position)
        actual = baked_weights(data, (x, y))
        assert actual is not None, (name, x, y)
        expected = [value / 255 for value in paints.get(name, (0, 0))]
        report["landscape_bake"]["cells"][name] = {"xy": [x, y], "weights": actual, "expected": expected}
        write()
        assert all(abs(a - b) <= 0.005 for a, b in zip(actual, expected)), (name, actual, expected)
    return positions


class GrassDataCheck:
    def __init__(self):
        self.ready_at = None
        self.cycle = 0
        self.phase = "setup"
        self.mask_sample = None
        self.tag_override_checked = False

    def stage(self, phase):
        self.phase = report["stage"] = phase
        write()

    def observe(self, position):
        data = self.grid.get_grass_map_sample(position)
        cell = self.grid.get_cell_at_location(position)
        kind, source = data.type.name.lower(), data.source.name.lower()
        status = "pending" if source == "unknown" else "classified"
        if source != "unknown" and kind == "none":
            status = "masked" if source == "pcg" else "empty"
        return {"xy": [data.coordinates.x, data.coordinates.y], "type": kind, "source": source,
                "chunk": [data.chunk_coordinates.x, data.chunk_coordinates.y],
                "local": [data.local_coordinates.x, data.local_coordinates.y],
                "status": status, "landscape_data_path": data.landscape_data_path,
                "ground_z": data.ground_z, "authored_roots": data.authored_root_count,
                "has_landscape_weights": data.has_landscape_weights,
                "landscape_weights": [data.landscape_normal_weight, data.landscape_dry_weight],
                "instances": cell.instance_count, "stumps": cell.stump_count, "fuel": cell.fuel,
                "moisture": cell.moisture, "burning": cell.burning, "burnt": cell.burnt,
                "burn_progress": cell.burn_progress}

    def start_cleanup(self, names):
        self.rebuilding = names
        for name in names:
            self.regions[name]["pcg"].cleanup_local(True)
        self.stage("initial_cleanup" if self.cycle == 0 else f"cycle_{self.cycle}_cleanup")

    def request_generate(self):
        pending = {}
        for name in self.rebuilding:
            entry = self.regions[name]
            pcg = entry["pcg"]
            if pcg.get_editor_property("generated") or next(grass_components(pcg.get_owner()), None):
                return
            pending[name] = self.observe(entry["root"])
        if verify_boundaries and "normal" in self.rebuilding:
            pending.update({name: self.observe(painted_positions[name])
                            for name in ("unpainted", "boundary_normal", "boundary_dry")})
        for name, cell in pending.items():
            if name == "fallback" and report["cycles"]:
                previous = report["cycles"][-1]["boundaries"]["outside"]
                if not previous["instances"]:
                    assert cell["status"] in ("empty", "pending"), cell
                    continue
            assert cell["status"] == "pending", (name, cell)
        report.setdefault("cleanup_observations", []).append(
            {"cycle": self.cycle, "cells": pending} if verify_boundaries else pending)
        for name in self.rebuilding:
            self.regions[name]["pcg"].generate_local(True)
        self.stage("initial_generate" if self.cycle == 0 else f"cycle_{self.cycle}_generate")

    def setup(self, world, pawn):
        self.stage("verify_initial_classification")
        self.grid = next(grid for grid in u.ObjectIterator(u.RTPSVegetationGridSubsystem)
                         if grid.get_outer() == world)
        self.regions = choose_regions(world, pawn.get_actor_location(), require_unbaked=verify_boundaries)
        if verify_landscape:
            for name in ("normal", "dry"):
                assert cell_key(self.regions[name]["root"]) == cell_key(painted_positions[name])
            control = self.observe(painted_positions["tie"])
            assert control["type"] == "normal" and control["source"] == "landscape", control
            report["landscape_controls"] = {"tie": control}
            for name in ("weak", "unpainted"):
                position = painted_positions[name]
                values = []
                for moisture, kind in ((0.2, "dry"), (0.21, "normal")):
                    self.grid.set_cell_moisture(position, moisture)
                    cell = self.observe(position)
                    assert cell["type"] == kind and cell["source"] == "distribution", cell
                    assert cell["has_landscape_weights"] and cell["instances"] > 0, cell
                    values.append(cell)
                report["landscape_controls"][name] = values
        report["sources"] = {name: {"pcg": values["pcg"].get_path_name(), "root": xyz(values["root"])}
                             for name, values in self.regions.items()}
        fallback = self.regions["fallback"]["root"]
        self.grid.set_cell_moisture(fallback, 0.2)
        dry = self.observe(fallback)
        self.grid.set_cell_moisture(fallback, 0.21)
        normal = self.observe(fallback)
        assert dry["source"] == normal["source"] == "distribution" and dry["instances"] > 0
        assert (dry["type"], normal["type"]) == ("dry", "normal")
        empty = u.Vector(fallback.x - 1_000_000, fallback.y - 1_000_000, fallback.z)
        empty_cell = self.observe(empty)
        assert empty_cell["source"] == "distribution" and empty_cell["type"] == "none"
        assert not self.grid.try_ignite_cell(empty)
        report["compatibility"] = {"moisture_threshold": [dry, normal], "empty_cell": empty_cell}
        if verify_boundaries:
            assert not dry["has_landscape_weights"] and not normal["has_landscape_weights"]
            if verify_final:
                self.outside_root = u.Vector(50, 1150, 91.25)
                self.grid.set_cell_moisture(self.outside_root, 0.2)
            report["grid_edges"] = self.check_grid_edges()
            report["bake_overlap"] = self.check_overlap(world)
            report["boundary_initial"] = self.check_boundaries()
        self.set_type("normal", "None")
        self.set_type("dry", "Normal" if verify_landscape else "Dry")
        self.start_cleanup(("normal", "dry"))

    def check_grid_edges(self):
        results = []
        for axis in (0, 1):
            for edge in (-1600, -100, 0, 100, 1600):
                for offset in (-1, 0, 1):
                    point = [550, 550, 0]
                    point[axis] = edge + offset
                    actual = self.observe(u.Vector(*point))
                    expected = [5, 5]
                    expected[axis] = edge // 100 - (offset < 0)
                    assert actual["xy"] == expected, (point, actual)
                    assert actual["chunk"] == [component // 16 for component in expected], (point, actual)
                    assert actual["local"] == [component % 16 for component in expected], (point, actual)
                    results.append({"world": point, "cell": actual["xy"], "chunk": actual["chunk"],
                                    "local": actual["local"]})
        return results

    def check_overlap(self, world):
        left = painted_positions["boundary_normal"]
        candidates = sorted(
            ((data, weights) for data in u.ObjectIterator(u.RTPSGrassLandscapeData)
             if data.get_world() == world and (weights := baked_weights(data, cell_key(left))) is not None),
            key=lambda entry: entry[0].get_path_name())
        assert len(candidates) == 2, candidates
        self.boundary_bakes = [data for data, _ in candidates]
        preferred, alternate = sorted(candidates, key=lambda entry: -entry[0].get_editor_property("bake_priority"))
        result = {"bake_candidates": [{"path": data.get_path_name(), "weights": weights,
                                       "priority": data.get_editor_property("bake_priority")}
                                      for data, weights in candidates]}
        alternate_data = alternate[0]
        original = alternate_data.get_editor_property("bake_priority")
        try:
            for name, priority, winner in (("main_priority", original, preferred),
                                           ("overlap_priority", 1, alternate),
                                           ("equal_priority", 0, candidates[0])):
                alternate_data.set_editor_property("bake_priority", priority)
                sample = self.observe(left)
                assert sample["landscape_data_path"] == winner[0].get_path_name(), sample
                assert sample["landscape_weights"] == winner[1], sample
                assert sample["source"] == "landscape"
                assert sample["type"] == ("dry" if winner[1][1] > winner[1][0] else "normal")
                result[name] = sample
        finally:
            alternate_data.set_editor_property("bake_priority", original)
        return result

    def check_boundaries(self):
        left = painted_positions["boundary_normal"]
        edge_x = left.x + 50
        probes = []
        for offset in (-1, 0, 1):
            position = u.Vector(edge_x + offset, left.y, left.z)
            cell = self.observe(position)
            assert cell["instances"] > 0 and cell["source"] == "landscape", cell
            assert cell["type"] == ("normal" if offset < 0 else "dry"), cell
            assert cell["landscape_weights"] == ([1.0, 0.0] if offset < 0 else [0.0, 1.0]), cell
            probes.append({"world": xyz(position), "sample": cell})
        unpainted = self.observe(painted_positions["unpainted"])
        fallback = self.regions["fallback"]
        outside = self.observe(fallback["root"])
        assert unpainted["has_landscape_weights"] and unpainted["landscape_weights"] == [0.0, 0.0], unpainted
        assert unpainted["source"] == "distribution" and unpainted["type"] == "normal"
        assert unpainted["instances"] > 0, unpainted
        assert not outside["has_landscape_weights"], outside
        assert outside["source"] == "distribution", outside
        if self.cycle:
            # A regenerated graph can change its distribution. Inspect the component's actual
            # transforms at the original cell without using the vegetation spatial index.
            xy = cell_key(fallback["root"])
            components = []
            for component in grass_components(fallback["pcg"].get_owner()):
                count = component.get_instance_count()
                matched = sum(cell_key(component.get_instance_transform(index, True).translation) == xy
                              for index in range(count))
                components.append({"path": component.get_path_name(), "instances": count, "roots_in_cell": matched})
            outside["regenerated_components"] = components
            expected_roots = sum(component["roots_in_cell"] for component in components)
            assert outside["instances"] >= expected_roots, outside
        expected_type = "normal" if outside["instances"] else "none"
        assert outside["type"] == expected_type, outside
        if expected_type == "none":
            assert not self.grid.try_ignite_cell(fallback["root"]), outside
        result = {"edge": probes, "unpainted": unpainted, "outside": outside}
        if verify_final:
            sample = self.observe(self.outside_root)
            owner = self.regions["normal"]["pcg"].get_owner()
            roots = sum(1 for _ in roots_in_cell(owner, self.outside_root))
            assert roots > 0 and sample["instances"] >= roots, (roots, sample)
            assert not sample["has_landscape_weights"] and sample["source"] == "distribution", sample
            assert sample["type"] == "dry", sample
            result["outside_live"] = dict(sample, proxy_roots=roots)
        return result

    def check_without_bakes(self):
        for data in self.boundary_bakes:
            data.destroy_actor()
        samples = []
        position = painted_positions["boundary_normal"]
        for moisture, expected in ((0.2, "dry"), (0.21, "normal")):
            self.grid.set_cell_moisture(position, moisture)
            sample = self.observe(position)
            assert not sample["has_landscape_weights"] and sample["source"] == "distribution", sample
            assert sample["type"] == expected and sample["instances"] > 0, sample
            samples.append(sample)
        return samples

    def set_type(self, region, new_type):
        pcg = self.regions[region]["pcg"]
        tags = [tag for tag in pcg.get_editor_property("component_tags")
                if not str(tag).startswith("RTPS.Grass.")]
        if new_type is not None:
            tags.append(u.Name(f"RTPS.Grass.{new_type}"))
        pcg.set_editor_property("component_tags", tags)

    def generated_cells(self):
        if any(not self.regions[name]["pcg"].get_editor_property("generated") for name in self.rebuilding):
            return None
        samples = {name: self.observe(self.regions[name]["root"]) for name in self.rebuilding}
        if any(sample["source"] == "unknown" for sample in samples.values()):
            return None
        return samples

    def ignite(self, now, samples):
        self.initial = {"none": self.mask_sample}
        for name in ("normal", "dry"):
            entry = self.regions[name]
            root = entry["root"]
            positions = [transform.translation for _, _, transform in roots_in_cell(entry["pcg"].get_owner(), root)]
            actual = samples.get(name) or self.observe(root)
            assert actual["source"] == ("landscape" if verify_landscape else "pcg") and actual["type"] == name, actual
            if verify_landscape and actual["authored_roots"] != len(positions):
                candidates = {}
                world = self.grid.get_outer()
                owners = {component.get_owner() for component in u.ObjectIterator(u.InstancedStaticMeshComponent)
                          if component.get_world() == world}
                for owner in owners:
                    if owner:
                        for component, _, transform in roots_in_cell(owner, root):
                            candidates.setdefault(component.get_path_name(), []).append(transform.translation.z)
                report.setdefault("root_count_diagnostics", {})[name] = {
                    path: {"count": len(heights), "min_z": min(heights)} for path, heights in candidates.items()
                }
                write()
            assert actual["authored_roots"] == len(positions) and positions, actual
            assert abs(actual["ground_z"] - min(p.z for p in positions)) < 0.001, actual
            self.initial[name] = actual
        self.grid.set_cell_moisture(self.regions["normal"]["root"], 0.05)
        self.grid.set_cell_moisture(self.regions["dry"]["root"], 1.0)
        for name in ("normal", "dry"):
            root = self.regions[name]["root"]
            assert self.observe(root)["type"] == name
            assert self.grid.try_ignite_cell(root)
        report["authored"] = self.initial
        report["ignition"] = {name: self.observe(self.regions[name]["root"]) for name in ("normal", "dry")}
        self.ignited_at = now
        self.stage("burnout")

    def check_burnout(self):
        sample = {name: self.observe(self.regions[name]["root"]) for name in ("normal", "dry")}
        assert sample["normal"]["burnt"] and sample["dry"]["burnt"], sample
        assert sample["normal"]["instances"] == self.initial["normal"]["instances"]
        assert sample["dry"]["instances"] == 0
        for name, cell in sample.items():
            assert cell["type"] == name and cell["ground_z"] == self.initial[name]["ground_z"]
            assert not self.grid.try_ignite_cell(self.regions[name]["root"])
        normal = self.regions["normal"]
        component, index, _ = same_root(normal["pcg"].get_owner(), normal["root"])
        material = component.get_material(0)
        if isinstance(material, u.MaterialInstanceDynamic):
            values = read_state(probe, component.get_world(), material.get_texture_parameter_value("GrassFireState"),
                                {k: self.regions[k]["root"] for k in ("normal", "dry")})
            assert abs(values["normal"] - 128 / 255) < 0.01 and values["dry"] > 0.99, values
            normal_scorch = round(values["normal"] * 255) / 128
            report["fire_texels"] = values
        else:
            stride = component.get_editor_property("num_custom_data_floats")
            assert stride >= 3
            normal_scorch = component.get_editor_property("per_instance_sm_custom_data")[index * stride + 2]
        assert normal_scorch == 1.0
        return {"cells": sample, "normal_scorch": normal_scorch}

    def cut(self, world, pawn):
        normal = self.regions["normal"]
        owner = normal["pcg"].get_owner()
        component = next(grass_components(owner))
        candidate = None
        for index in range(0, component.get_instance_count(), 97):
            root = component.get_instance_transform(index, True).translation
            if u.MathLibrary.vector_distance(root, normal["root"]) > 300:
                candidate = root
                break
        assert candidate is not None
        u.MaterialLibrary.set_scalar_parameter_value(world, interaction, "CutRadius", 35.0)
        assert pawn.set_actor_location(candidate + u.Vector(0, 0, 110), False, True)
        assert pawn.capture_grass_cut() > 0
        wave = json.loads(cuts.read_text(encoding="utf-8").splitlines()[-1])
        components = {component.get_path_name() for component in grass_components(owner)}
        entry = next(entry for entry in wave["instances"] if entry["component"] in components)
        self.cut_root = u.Vector(*entry["root"])
        self.cut_at = u.GameplayStatics.get_time_seconds(world)
        report["cut"] = {"root": entry["root"], "initial": self.observe(self.cut_root)}
        assert report["cut"]["initial"]["stumps"] > 0
        assert report["cut"]["initial"]["type"] == "normal"
        self.rebuild(world)

    def rebuild(self, world):
        self.cycle += 1
        u.GameplayStatics.set_global_time_dilation(world, 0.035 if self.cycle < 3 else 1.0)
        self.start_cleanup(("normal", "dry", "fallback") if verify_boundaries else ("normal", "dry"))

    def verify_cycle(self, world, now, generated):
        owner = self.regions["normal"]["pcg"].get_owner()
        survivor = same_root(owner, self.cut_root)
        assert (survivor is not None) == (self.cycle < 3)
        for name in ("normal", "dry"):
            actual = generated[name]
            for key in ("type", "source", "ground_z", "authored_roots", "landscape_weights"):
                assert actual[key] == self.initial[name][key], (name, key, actual)
        sample = self.check_burnout()
        sample.update(cycle=self.cycle, generated=generated, cut_root_present=survivor is not None,
                      cut_age_seconds=now - self.cut_at, cut_cell=self.observe(self.cut_root))
        if verify_boundaries:
            sample["boundaries"] = self.check_boundaries()
        if survivor:
            sample["cut_scale"] = xyz(survivor[2].scale3d)
        if self.cycle == 2:
            assert sample["cut_scale"][0] < report["cycles"][0]["cut_scale"][0], sample
        report["cycles"].append(sample)
        u.GameplayStatics.set_global_time_dilation(world, 1.0)
        if self.cycle == 3:
            if verify_boundaries:
                self.stage("legacy_without_bakes")
                report["legacy_without_bakes"] = self.check_without_bakes()
            return finish()
        self.stage("wait_for_fade" if self.cycle == 1 else "wait_for_expiry")
        return True

    def tick(self, _):
        try:
            assert time.monotonic() < deadline, "Timed out while verifying PCG data"
            world = editor.get_game_world()
            pawn = u.GameplayStatics.get_player_pawn(world, 0) if world else None
            if not pawn:
                return True
            now = u.GameplayStatics.get_time_seconds(world)
            if self.ready_at is None:
                self.ready_at = now
            if now - self.ready_at < 5.0:
                return True
            if self.phase == "setup":
                self.setup(world, pawn)
            elif self.phase.endswith("_cleanup"):
                self.request_generate()
            elif self.phase.endswith("_generate"):
                if (samples := self.generated_cells()) is not None:
                    if self.cycle:
                        return self.verify_cycle(world, now, samples)
                    if self.mask_sample is None:
                        self.mask_sample = samples["normal"]
                        assert self.mask_sample["source"] == "pcg" and self.mask_sample["type"] == "none"
                        assert self.mask_sample["instances"] > 0 and self.mask_sample["authored_roots"] > 0
                        assert not self.grid.try_ignite_cell(self.regions["normal"]["root"])
                        report["explicit_mask_blocks_ignition"] = True
                        self.set_type("normal", "Dry" if verify_landscape else "Normal")
                        if verify_landscape:
                            tagged = samples["dry"]
                            assert tagged["source"] == "pcg" and tagged["type"] == "normal", tagged
                            assert tagged["landscape_weights"] == [0.0, 1.0], tagged
                            report["pcg_normal_over_landscape_dry"] = tagged
                            self.set_type("dry", None)
                            self.start_cleanup(("normal", "dry"))
                        else:
                            self.start_cleanup(("normal",))
                    elif verify_landscape and not self.tag_override_checked:
                        tagged = samples["normal"]
                        assert tagged["source"] == "pcg" and tagged["type"] == "dry", tagged
                        assert tagged["landscape_weights"] == [1.0, 0.0], tagged
                        report["pcg_dry_over_landscape_normal"] = tagged
                        self.tag_override_checked = True
                        self.set_type("normal", None)
                        self.start_cleanup(("normal",))
                    else:
                        self.ignite(now, samples)
            elif self.phase == "burnout" and now - self.ignited_at >= 4.5:
                report["burnout"] = self.check_burnout()
                self.cut(world, pawn)
            elif self.phase == "wait_for_fade" and now - self.cut_at >= 3.35:
                self.rebuild(world)
            elif self.phase == "wait_for_expiry" and now - self.cut_at >= 4.25:
                self.rebuild(world)
            return True
        except Exception:
            return finish(traceback.format_exc())


try:
    write()
    assert not cuts.exists(), "Use a fresh output directory"
    interaction = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    assert interaction and levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    if verify_landscape:
        report["stage"] = "paint_and_bake_landscape_layers"
        write()
        painted_positions = prepare_landscape_weights()
    report["stage"] = "start_pie"
    write()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    probe = build_probe()
    levels.editor_request_begin_play()
    check = GrassDataCheck()
    ticker = u.register_ticker_callback(check.tick, 0.0)
except Exception:
    finish(traceback.format_exc())
