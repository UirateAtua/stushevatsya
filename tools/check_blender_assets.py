#!/usr/bin/env python3
"""Validate Blender-exported SBMESH sources and their level references (stdlib only)."""
import argparse
import ast
import json
import math
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_textures import TEXTURES  # noqa: E402

AVAILABLE_MATERIALS = set(TEXTURES)


def fail(message):
    raise ValueError(message)


def finite_vector(value, count, label):
    if not isinstance(value, list) or len(value) != count:
        fail(f"{label} must contain {count} numbers")
    if any(isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v) for v in value):
        fail(f"{label} must contain finite numbers")
    return value


def load_source(path):
    if os.path.getsize(path) > 16 * 1024 * 1024:
        fail(f"{path}: SBMESH source exceeds the 16 MiB safety limit")
    with open(path, "r", encoding="utf-8") as handle:
        data = json.load(handle)
    if not isinstance(data, dict) or data.get("format") != "SBMESH" or data.get("version") != 1:
        fail(f"{path}: unsupported SBMESH format/version")
    if data.get("coordinate_system") != "signal-below-y-up":
        fail(f"{path}: coordinate_system must be signal-below-y-up")
    objects = data.get("objects")
    if not isinstance(objects, list) or not objects:
        fail(f"{path}: objects must be a non-empty array")
    found = {}
    for oi, obj in enumerate(objects):
        if not isinstance(obj, dict) or not isinstance(obj.get("name"), str) or not obj["name"]:
            fail(f"{path}: objects[{oi}] needs a non-empty name")
        name = obj["name"]
        if name in found:
            fail(f"{path}: duplicate object name {name}")
        triangles = obj.get("triangles")
        if not isinstance(triangles, list) or not triangles:
            fail(f"{path}: object {name} has no triangles")
        for ti, tri in enumerate(triangles):
            where = f"{path}: {name}.triangles[{ti}]"
            if not isinstance(tri, dict) or not isinstance(tri.get("material"), str) or not tri["material"]:
                fail(f"{where}: material must be a non-empty string")
            if tri["material"] not in AVAILABLE_MATERIALS:
                fail(f"{where}: material {tri['material']!r} has no generated texture")
            vertices = [finite_vector(v, 3, where + ".vertices") for v in tri.get("vertices", [])]
            uvs = [finite_vector(v, 2, where + ".uvs") for v in tri.get("uvs", [])]
            if len(vertices) != 3 or len(uvs) != 3:
                fail(f"{where}: vertices and uvs must each contain three entries")
            normal = finite_vector(tri.get("normal"), 3, where + ".normal")
            normal_length = math.sqrt(sum(v * v for v in normal))
            if not 0.99 <= normal_length <= 1.01:
                fail(f"{where}: normal must be normalized")
            a = [vertices[1][k] - vertices[0][k] for k in range(3)]
            b = [vertices[2][k] - vertices[0][k] for k in range(3)]
            cross = (a[1]*b[2] - a[2]*b[1], a[2]*b[0] - a[0]*b[2], a[0]*b[1] - a[1]*b[0])
            if sum(v * v for v in cross) <= 1e-12:
                fail(f"{where}: degenerate triangle")
        found[name] = len(triangles)
    return found


def exact_file(root, relative):
    if not isinstance(relative, str) or not relative or relative.startswith("/") or "\\" in relative or ":" in relative:
        return None
    parts = relative.split("/")
    if any(part in ("", ".", "..") for part in parts):
        return None
    root_real = os.path.realpath(root)
    current = root_real
    for index, part in enumerate(parts):
        try:
            entries = os.listdir(current)
        except OSError:
            return None
        if part not in entries:
            return None
        current = os.path.join(current, part)
        resolved = os.path.realpath(current)
        try:
            if os.path.commonpath((root_real, resolved)) != root_real:
                return None
        except ValueError:
            return None
        if index < len(parts) - 1 and not os.path.isdir(current):
            return None
    return current if os.path.isfile(current) else None


def check_exporter_source(project_root):
    """Catch source-level failures in the Blender-only exporter when Blender is absent."""
    exporter_path = os.path.join(project_root, "tools", "blender", "export_sbmesh.py")
    with open(exporter_path, "r", encoding="utf-8") as handle:
        tree = ast.parse(handle.read(), filename=exporter_path)
    function = next((node for node in tree.body
                     if isinstance(node, ast.FunctionDef) and node.name == "export_object"), None)
    if function is None:
        fail("export_sbmesh.py is missing export_object()")
    stores = [node.lineno for node in ast.walk(function)
              if isinstance(node, ast.Name) and node.id == "transform" and isinstance(node.ctx, ast.Store)]
    loads = [node.lineno for node in ast.walk(function)
             if isinstance(node, ast.Name) and node.id == "transform" and isinstance(node.ctx, ast.Load)]
    if not stores or not loads or min(stores) >= min(loads):
        fail("export_sbmesh.py must initialize transform before using it")
    return True


def check_references(project_root, levels_dir):
    checked = 0
    for filename in sorted(os.listdir(levels_dir)):
        if not filename.endswith(".json"):
            continue
        level_path = os.path.join(levels_dir, filename)
        with open(level_path, "r", encoding="utf-8") as handle:
            level = json.load(handle)
        if not isinstance(level, dict):
            fail(f"{filename}: level root must be an object")
        mesh_props = level.get("mesh_props", [])
        if not isinstance(mesh_props, list):
            fail(f"{filename}: mesh_props must be an array")
        for index, ref in enumerate(mesh_props):
            where = f"{filename}: mesh_props[{index}]"
            if not isinstance(ref, dict):
                fail(f"{where} must be an object")
            source = ref.get("source")
            path = exact_file(project_root, source)
            if path is None:
                fail(f"{where} source missing or invalid: {source}")
            names = load_source(path)
            obj = ref.get("object")
            if obj not in names:
                fail(f"{where} object {obj!r} is not present in {source}")
            checked += 1
    return checked


def self_test():
    project_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    check_exporter_source(project_root)
    payload = {
        "format": "SBMESH", "version": 1, "coordinate_system": "signal-below-y-up",
        "objects": [{"name": "cube", "triangles": [{
            "material": "painted_metal", "vertices": [[0,0,0],[1,0,0],[0,1,0]],
            "normal": [0,0,1], "uvs": [[0,0],[1,0],[0,1]]}]}]}
    with tempfile.TemporaryDirectory() as folder:
        source = os.path.join(folder, "good.json")
        with open(source, "w", encoding="utf-8") as handle:
            json.dump(payload, handle)
        assert load_source(source) == {"cube": 1}
        mutations = (
            lambda d: d.update(version=2),
            lambda d: d.update(coordinate_system="z-up"),
            lambda d: d["objects"].append(d["objects"][0]),
            lambda d: d["objects"][0]["triangles"][0].update(vertices=[[0,0,0],[1,0,0],[2,0,0]]),
            lambda d: d["objects"][0]["triangles"][0].update(normal=[0,0,0]),
            lambda d: d["objects"][0]["triangles"][0].update(uvs=[[0,0],[1,0]]),
            lambda d: d["objects"][0]["triangles"][0].update(material=""),
            lambda d: d["objects"][0]["triangles"][0].update(material="missing_texture"),
        )
        for mutate in mutations:
            bad = json.loads(json.dumps(payload))
            mutate(bad)
            with open(source, "w", encoding="utf-8") as handle:
                json.dump(bad, handle)
            try:
                load_source(source)
            except (ValueError, KeyError, TypeError):
                continue
            raise AssertionError("SBMESH self-test accepted invalid input")

        project = os.path.join(folder, "project")
        levels = os.path.join(project, "levels_src")
        source_dir = os.path.join(project, "level_assets", "blender")
        os.makedirs(levels)
        os.makedirs(source_dir)
        source_rel = "level_assets/blender/props.sbmesh.json"
        source_path = os.path.join(project, source_rel)
        with open(source_path, "w", encoding="utf-8") as handle:
            json.dump(payload, handle)
        level = {"mesh_props": [{"id": "test_prop", "source": source_rel, "object": "cube"}]}
        with open(os.path.join(levels, "test.json"), "w", encoding="utf-8") as handle:
            json.dump(level, handle)
        assert check_references(project, levels) == 1
        level["mesh_props"][0]["source"] = "../outside.json"
        with open(os.path.join(levels, "test.json"), "w", encoding="utf-8") as handle:
            json.dump(level, handle)
        try:
            check_references(project, levels)
        except (ValueError, KeyError, TypeError):
            pass
        else:
            raise AssertionError("SBMESH self-test accepted a path escaping the project")
    print("check_blender_assets self-test: OK")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project-root", default=".")
    parser.add_argument("--levels", default="levels_src")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    root = os.path.abspath(args.project_root)
    levels = os.path.join(root, args.levels)
    if not os.path.isdir(levels):
        print(f"check_blender_assets: missing levels directory: {levels}", file=sys.stderr)
        return 1
    try:
        count = check_references(root, levels)
    except (OSError, ValueError, json.JSONDecodeError, KeyError, TypeError) as error:
        print(f"check_blender_assets: {error}", file=sys.stderr)
        return 1
    print(f"check_blender_assets: validated {count} Blender mesh references")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
