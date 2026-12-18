"""Exercise three real PCG rebuilds in BezierGrassTest using a fresh output directory."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_PCG_RESTORE_TEST_DIR"])
output = folder / "S08E-result.json"
cuts_path = folder / "cuts.jsonl"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "load_level", "cycles": []}
deadline = time.monotonic() + 240


def write():
    pending = output.with_suffix(".tmp")
    pending.write_text(json.dumps(report, indent=2), encoding="utf-8")
    pending.replace(output)


def finish(world, ok, error=None):
    report.update(result="PASS" if ok else "FAIL", error=error)
    write()
    if world:
        u.GameplayStatics.set_global_time_dilation(world, 1.0)
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def cell_xy(location):
    return math.floor(location.x / 100), math.floor(location.y / 100)


def xyz(value):
    return [value.x, value.y, value.z]


def is_grass(component):
    mesh = component.get_editor_property("static_mesh")
    return mesh and mesh.get_name() == "SM_Grass"


def grass_components(owner):
    return [component for component in owner.get_components_by_class(u.InstancedStaticMeshComponent)
            if is_grass(component)]


def read_blade(component, index, transform):
    stride = component.get_editor_property("num_custom_data_floats")
    data = component.get_editor_property("per_instance_sm_custom_data")
    base = stride * index
    assert stride >= 2, "The generated grass has no blade shape channels"
    return {"scale": xyz(transform.scale3d), "shape": [data[base + i] for i in range(2)],
            "scorch": data[base + 2] if stride > 2 else 0.0}


def sample_root(component, location):
    for index in component.get_instances_overlapping_sphere(location, 190.0, True):
        transform = component.get_instance_transform(index, True)
        if cell_xy(transform.translation) == cell_xy(location):
            return transform.translation, read_blade(component, index, transform)
    return None


def find_roots(owner, root):
    matches = []
    for component in grass_components(owner):
        for index in component.get_instances_overlapping_sphere(root, 150.0, True):
            transform = component.get_instance_transform(index, True)
            if u.MathLibrary.vector_distance(root, transform.translation) < 0.005:
                matches.append(read_blade(component, index, transform))
    return matches


class RestoreCheck:
    def __init__(self):
        self.ready_at = None
        self.phase = "setup"
        self.cycle = 0

    def cut(self, pawn, x, y):
        world = pawn.get_world()
        u.MaterialLibrary.set_scalar_parameter_value(world, interaction, "CutRadius", 36.0)
        assert pawn.set_actor_location(u.Vector(x, y, self.origin.z), False, True)
        cut_time = u.GameplayStatics.get_time_seconds(world)
        assert pawn.capture_grass_cut() > 0, "No PCG grass in the cut radius"
        wave = json.loads(cuts_path.read_text(encoding="utf-8").splitlines()[-1])
        components = {component.get_path_name(): component for component in grass_components(self.owner)}
        entries = [entry for entry in wave["instances"] if entry["component"] in components]
        assert entries, "The cut missed the selected PCG owner"
        entry = entries[0]
        component = components[entry["component"]]
        root = u.Vector(*entry["root"])
        transform = component.get_instance_transform(entry["instance_index"], True)
        assert u.MathLibrary.vector_distance(root, transform.translation) < 0.005
        blade = read_blade(component, entry["instance_index"], transform)
        return {"root": root, "blade": blade, "time": cut_time,
                "captured": len(entries), "cut_fraction": entry["cut_t"]}

    def setup(self, world, pawn, now):
        self.grid = next(grid for grid in u.ObjectIterator(u.RTPSVegetationGridSubsystem)
                         if grid.get_outer() == world)
        self.origin = pawn.get_actor_location()
        x, y = cell_xy(self.origin)
        seed = u.Vector((x + 0.5) * 100.0, (y + 0.5) * 100.0, self.origin.z)
        locations = {"expired": seed, "live": seed + u.Vector(0, 300, 0),
                     "dry": seed + u.Vector(300, 0, 0), "scorched": seed + u.Vector(300, 300, 0),
                     "untouched": seed + u.Vector(600, 0, 0)}
        for component in u.ObjectIterator(u.InstancedStaticMeshComponent):
            if component.get_world() != world or not is_grass(component):
                continue
            owner = component.get_owner()
            pcg = owner.get_component_by_class(u.PCGComponent)
            if not pcg or not pcg.get_editor_property("generated"):
                continue
            samples = {name: sample_root(component, location) for name, location in locations.items()}
            if all(samples.values()):
                self.owner, self.pcg, self.samples = owner, pcg, samples
                break
        else:
            raise AssertionError("Could not find the five grass samples in one generated PCG component")

        root, _ = self.samples["expired"]
        self.expired = self.cut(pawn, root.x, root.y)
        dry, _ = self.samples["dry"]
        for dx, dy in ((0, 0), (100, 0), (-100, 0), (0, 100), (0, -100)):
            self.grid.set_cell_moisture(dry + u.Vector(dx, dy, 0), 1.0)
        self.grid.set_cell_moisture(dry, 0.05)
        normal, _ = self.samples["scorched"]
        self.grid.set_cell_moisture(normal, 1.0)
        assert self.grid.try_ignite_cell(dry) and self.grid.try_ignite_cell(normal)
        report["target_pcg"] = self.pcg.get_path_name()
        report["sample_roots"] = {name: xyz(sample[0]) for name, sample in self.samples.items()}
        report["sample_roots"]["expired"] = xyz(self.expired["root"])
        report["initial_cut_count"] = self.expired["captured"]
        self.phase = report["stage"] = "await_initial_burnout"
        self.started_at = now
        write()

    def start_cycle(self, world, cycle):
        self.cycle = cycle
        self.cycle_started = time.monotonic()
        self.last_snapshot = None
        u.GameplayStatics.set_global_time_dilation(world, 0.05 if cycle <= 2 else 1.0)
        self.phase = "cleanup"
        report["stage"] = f"cycle_{cycle}_cleanup"
        self.pcg.cleanup_local(True)
        write()

    def snapshot(self, now):
        live = self.live["root"]
        live_cell = self.grid.get_cell_at_location(live)
        return {"age_seconds": now - self.live["time"],
                "original_cut_fraction": self.live["cut_fraction"],
                "live_root": find_roots(self.owner, live),
                "live_cell_stumps": live_cell.stump_count, "live_cell_stump_fuel": live_cell.stump_fuel,
                "expired_root": find_roots(self.owner, self.expired["root"]),
                "dry_root": find_roots(self.owner, self.samples["dry"][0]),
                "scorched_root": find_roots(self.owner, self.samples["scorched"][0]),
                "untouched_root": find_roots(self.owner, self.samples["untouched"][0]),
                "dry_cell_instances": self.grid.get_cell_at_location(self.samples["dry"][0]).instance_count,
                "instance_count": sum(c.get_instance_count() for c in grass_components(self.owner))}

    def validate_cycle(self, world, now):
        assert time.monotonic() - self.cycle_started < 65, f"PCG cycle {self.cycle} did not restore state"
        if self.phase == "cleanup":
            if self.pcg.get_editor_property("generated") or grass_components(self.owner):
                return True
            self.pcg.generate_local(True)
            self.phase = "regeneration"
            report["stage"] = f"cycle_{self.cycle}_regeneration"
            write()
            return True

        if not self.pcg.get_editor_property("generated"):
            return True
        snap = self.snapshot(now)
        self.last_snapshot = snap
        if (snap["expired_root"] or snap["dry_root"] or snap["dry_cell_instances"]
                or snap["scorched_root"] != [self.expected_scorched]
                or snap["untouched_root"] != [self.samples["untouched"][1]]):
            return True
        age = snap["age_seconds"]
        if self.cycle <= 2:
            if len(snap["live_root"]) != 1 or snap["live_cell_stumps"] != self.live_count:
                return True
            if not math.isclose(snap["live_cell_stump_fuel"], self.live_fuel, abs_tol=0.0001):
                return True
            actual = snap["live_root"][0]
            for key in ("shape", "scorch"):
                assert actual[key] == self.live["blade"][key], (key, snap)
            ratio = math.dist((0, 0, 0), actual["scale"]) / math.dist((0, 0, 0), self.live["blade"]["scale"])
            if self.cycle == 1:
                assert age < 3 and math.isclose(ratio, 1.0, abs_tol=0.001), snap
            else:
                assert 3.0 < age < 4.0, snap
                alpha = age - 3.0
                eased = 2 * alpha * alpha if alpha < 0.5 else 1 - 2 * (1 - alpha) ** 2
                assert math.isclose(ratio, 1 - 0.99 * eased, abs_tol=0.08), snap
            snap["live_scale_ratio"] = ratio
        elif snap["live_root"] or snap["live_cell_stumps"]:
            return True

        snap["cycle"] = self.cycle
        snap["cleanup_was_empty"] = True
        report["cycles"].append(snap)
        if self.cycle == 3:
            assert report["cycles"][0]["instance_count"] == report["cycles"][1]["instance_count"]
            assert report["cycles"][1]["instance_count"] - snap["instance_count"] == self.live["captured"]
            report["stage"] = "complete"
            return finish(world, True)

        u.GameplayStatics.set_global_time_dilation(world, 1.0)
        self.phase = report["stage"] = "await_fade" if self.cycle == 1 else "await_expiry"
        write()
        return True

    def tick(self, _):
        world = editor.get_game_world()
        try:
            assert time.monotonic() < deadline, "Timed out waiting for S08-E verification"
            controller = u.GameplayStatics.get_player_controller(world, 0) if world else None
            pawn = controller.get_controlled_pawn() if controller else None
            if not pawn:
                return True
            now = u.GameplayStatics.get_time_seconds(world)
            if self.ready_at is None:
                self.ready_at = now
            if now - self.ready_at < 5.0:
                return True
            if self.phase == "setup":
                self.setup(world, pawn, now)
            elif self.phase == "await_initial_burnout" and now - self.started_at >= 8.0:
                assert not find_roots(self.owner, self.expired["root"])
                assert not find_roots(self.owner, self.samples["dry"][0])
                self.expected_scorched = {**self.samples["scorched"][1], "scorch": 1.0}
                assert find_roots(self.owner, self.samples["scorched"][0]) == [self.expected_scorched]
                root, _ = self.samples["live"]
                self.live = self.cut(pawn, root.x, root.y)
                report["sample_roots"]["live"] = xyz(self.live["root"])
                state = self.grid.get_cell_at_location(self.live["root"])
                self.live_count, self.live_fuel = state.stump_count, state.stump_fuel
                assert self.live_count > 0 and self.live_fuel > 0
                self.start_cycle(world, 1)
            elif self.phase == "await_fade" and now - self.live["time"] >= 3.30:
                self.start_cycle(world, 2)
            elif self.phase == "await_expiry" and now - self.live["time"] >= 4.25:
                assert not find_roots(self.owner, self.live["root"])
                self.start_cycle(world, 3)
            elif self.phase in ("cleanup", "regeneration"):
                return self.validate_cycle(world, now)
            return True
        except Exception:
            if getattr(self, "last_snapshot", None) is not None:
                report["last_snapshot"] = self.last_snapshot
            return finish(world, False, traceback.format_exc())


try:
    write()
    assert not cuts_path.exists(), "Use a fresh output directory"
    interaction = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    assert interaction and levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    check = RestoreCheck()
    ticker = u.register_ticker_callback(check.tick, 0.0)
except Exception:
    finish(None, False, traceback.format_exc())
