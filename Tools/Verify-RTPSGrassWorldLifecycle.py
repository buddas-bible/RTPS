"""Check that BezierGrassTest starts clean after ending PIE with live grass state."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_GRASS_LIFECYCLE_TEST_DIR"])
output = folder / "world-lifecycle-result.json"
cuts = folder / "cuts.jsonl"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "load_level", "sessions": []}
deadline = time.monotonic() + 210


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


def grass_components(world):
    for component in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if component.get_world() == world:
            mesh = component.get_editor_property("static_mesh")
            if mesh and mesh.get_name() == "SM_Grass":
                yield component


def fire_effect_count(world):
    return sum(component.get_world() == world and component.is_active()
               and (asset := component.get_asset()) is not None
               and asset.get_name() == "NS_VegetationFire"
               for component in u.ObjectIterator(u.NiagaraComponent))


def observe_cell(grid, position):
    cell = grid.get_cell_at_location(position)
    return {"instances": cell.instance_count, "stumps": cell.stump_count,
            "moisture": cell.moisture, "fuel": cell.fuel,
            "burning": cell.burning, "burnt": cell.burnt}


def same_root(world, entry):
    root = u.Vector(*entry["root"])
    for component in grass_components(world):
        for index in component.get_instances_overlapping_sphere(root, 1.0, True):
            transform = component.get_instance_transform(index, True)
            if u.MathLibrary.vector_distance(transform.translation, root) < 0.005:
                return component, transform.scale3d
    raise AssertionError(f"Missing restored root at {entry['root']}")


class LifecycleCheck:
    def __init__(self):
        self.session = 0
        self.phase = "start"
        self.ready_at = None
        self.cut = None
        self.ignition = None
        self.original_fire_cell = None
        self.pcg = None

    def begin(self):
        self.session += 1
        self.ready_at = None
        self.phase = "spawn"
        self.sample = {"session": self.session}
        report["sessions"].append(self.sample)
        report["stage"] = f"session_{self.session}_spawn"
        write()
        levels.editor_request_begin_play()

    def check_fresh_world(self, world, pawn, grid):
        if self.ignition is None:
            location = pawn.get_actor_location()
            x, y = math.floor(location.x / 100), math.floor(location.y / 100)
            self.ignition = u.Vector((x + 2.5) * 100, (y + 0.5) * 100, location.z)
            self.original_fire_cell = observe_cell(grid, self.ignition)
        fire_cell = observe_cell(grid, self.ignition)
        effects = fire_effect_count(world)
        assert fire_cell == self.original_fire_cell and fire_cell["instances"] > 0
        assert not fire_cell["burning"] and not fire_cell["burnt"] and effects == 0
        assert grid.sample_burnt_ground(self.ignition) == 0.0
        self.sample["initial_fire_cell"] = fire_cell
        self.sample["initial_fire_effects"] = effects
        if self.cut:
            _, scale = same_root(world, self.cut)
            assert all(abs(actual - expected) < 0.001
                       for actual, expected in zip((scale.x, scale.y, scale.z), self.cut["scale"]))
            cut_cell = observe_cell(grid, u.Vector(*self.cut["root"]))
            assert cut_cell["stumps"] == 0 and cut_cell["instances"] > 0
            self.sample["restored_cut_root"] = self.cut["root"]
            self.sample["initial_cut_cell"] = cut_cell
        write()

    def seed_live_state(self, world, pawn, grid):
        captured = pawn.capture_grass_cut()
        assert captured > 0, "The cut did not reach any generated grass"
        wave = json.loads(cuts.read_text(encoding="utf-8").splitlines()[-1])
        assert wave["captured"] == captured
        if self.cut is None:
            self.cut = wave["instances"][0]
        else:
            assert any(entry["root"] == self.cut["root"] for entry in wave["instances"]), (
                "The same root could not be cut again in the next PIE session"
            )
        component, _ = same_root(world, self.cut)
        self.pcg = component.get_owner().get_component_by_class(u.PCGComponent)
        assert self.pcg and self.pcg.get_editor_property("generated")
        self.sample["captured_roots"] = captured
        grid.set_cell_moisture(self.ignition, 0.25)
        assert grid.try_ignite_cell(self.ignition)
        self.phase = "live"
        report["stage"] = f"session_{self.session}_wait_for_live_state"
        write()

    def end(self):
        self.pcg = None
        self.phase = "end"
        report["stage"] = f"session_{self.session}_end_play"
        write()
        levels.editor_request_end_play()

    def tick(self, _):
        try:
            assert time.monotonic() < deadline, "Timed out during PIE lifecycle verification"
            if self.phase == "start":
                self.begin()
                return True
            world = editor.get_game_world()
            if self.phase == "end":
                if levels.is_in_play_in_editor() or world:
                    return True
                self.sample["world_disposed"] = True
                if self.session == 3:
                    return finish()
                self.begin()
                return True
            controller = u.GameplayStatics.get_player_controller(world, 0) if world else None
            pawn = controller.get_controlled_pawn() if controller else None
            if not pawn:
                return True
            now = u.GameplayStatics.get_time_seconds(world)
            if self.ready_at is None:
                self.ready_at = now
            if now - self.ready_at < 5.0:
                return True
            grid = next(grid for grid in u.ObjectIterator(u.RTPSVegetationGridSubsystem)
                        if grid.get_outer() == world)
            if self.phase == "spawn":
                self.check_fresh_world(world, pawn, grid)
                if self.session == 3:
                    self.end()
                else:
                    self.seed_live_state(world, pawn, grid)
            elif self.phase == "live":
                fire_cell = observe_cell(grid, self.ignition)
                cut_cell = observe_cell(grid, u.Vector(*self.cut["root"]))
                effects = fire_effect_count(world)
                if not (fire_cell["burning"] and effects > 0 and cut_cell["stumps"] > 0):
                    return True
                self.sample.update(live_fire=fire_cell, live_stumps=cut_cell["stumps"], live_effects=effects)
                if self.session == 1:
                    self.end()
                else:
                    u.GameplayStatics.set_global_time_dilation(world, 0.05)
                    self.pcg.cleanup_local(True)
                    self.phase = "pcg_cleanup"
                    report["stage"] = "session_2_pcg_cleanup"
                    write()
            elif self.phase == "pcg_cleanup" and not self.pcg.get_editor_property("generated"):
                self.pcg.generate_local(True)
                self.sample["pcg_generate_requested_before_end"] = True
                self.end()
            return True
        except Exception:
            return finish(traceback.format_exc())


try:
    write()
    assert not cuts.exists(), "The verification requires a fresh cuts.jsonl"
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    check = LifecycleCheck()
    ticker = u.register_ticker_callback(check.tick, 0.0)
except Exception:
    finish(traceback.format_exc())
