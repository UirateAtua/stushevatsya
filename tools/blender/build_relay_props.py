"""Create a small low-poly treatment-room prop set and export SBMESH.

Run:
  blender --background --python tools/blender/build_relay_props.py -- \
      --output level_assets/blender/relay_props.sbmesh.json

The generated scene contains a medical trolley, a wheeled IV stand and a wall
monitor. The script uses only Blender's bundled Python API; there are no external
asset dependencies. Material names intentionally match gen_textures.py.
"""
import argparse
import math
import os
import sys

import bpy
from mathutils import Vector


def args_after_separator():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True)
    return parser.parse_args(argv)


def material(name):
    value = bpy.data.materials.get("SB_" + name)
    if value is None:
        value = bpy.data.materials.new("SB_" + name)
    return value


def builder(name):
    return {"name": name, "vertices": [], "faces": [], "materials": [], "face_materials": []}


def add_material(data, name):
    if name not in data["materials"]:
        data["materials"].append(name)
    return data["materials"].index(name)


def add_box(data, center, size, mat):
    x, y, z = center
    sx, sy, sz = (v * 0.5 for v in size)
    base = len(data["vertices"])
    data["vertices"].extend([
        (x-sx, y-sy, z-sz), (x+sx, y-sy, z-sz),
        (x+sx, y+sy, z-sz), (x-sx, y+sy, z-sz),
        (x-sx, y-sy, z+sz), (x+sx, y-sy, z+sz),
        (x+sx, y+sy, z+sz), (x-sx, y+sy, z+sz),
    ])
    faces = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4),
             (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
    slot = add_material(data, mat)
    for face in faces:
        data["faces"].append(tuple(base + v for v in face))
        data["face_materials"].append(slot)


def add_cylinder(data, center, radius, depth, axis, mat, sides=8):
    cx, cy, cz = center
    axis_vec = Vector(axis).normalized()
    helper = Vector((0.0, 0.0, 1.0)) if abs(axis_vec.z) < 0.9 else Vector((0.0, 1.0, 0.0))
    u = axis_vec.cross(helper).normalized()
    v = axis_vec.cross(u).normalized()
    base = len(data["vertices"])
    for end in (-0.5, 0.5):
        for i in range(sides):
            angle = 2.0 * math.pi * i / sides
            point = (Vector(center) + axis_vec * (end * depth) +
                     radius * (math.cos(angle) * u + math.sin(angle) * v))
            data["vertices"].append((point.x, point.y, point.z))
    slot = add_material(data, mat)
    data["faces"].append(tuple(base + i for i in reversed(range(sides))))
    data["face_materials"].append(slot)
    data["faces"].append(tuple(base + sides + i for i in range(sides)))
    data["face_materials"].append(slot)
    for i in range(sides):
        j = (i + 1) % sides
        data["faces"].append((base+i, base+j, base+sides+j, base+sides+i))
        data["face_materials"].append(slot)


def finish_object(data):
    mesh = bpy.data.meshes.new(data["name"] + "Mesh")
    mesh.from_pydata(data["vertices"], [], data["faces"])
    mesh.update()
    mesh.materials.clear()
    for material_name in data["materials"]:
        mesh.materials.append(material(material_name))
    for polygon, slot in zip(mesh.polygons, data["face_materials"]):
        polygon.material_index = slot
        polygon.use_smooth = False
    uv_layer = mesh.uv_layers.new(name="SB_UV")
    for polygon in mesh.polygons:
        axis = max(range(3), key=lambda index: abs(polygon.normal[index]))
        for loop_index in polygon.loop_indices:
            vertex = mesh.vertices[mesh.loops[loop_index].vertex_index].co
            if axis == 0:
                uv = (vertex.y, vertex.z)
            elif axis == 1:
                uv = (vertex.x, vertex.z)
            else:
                uv = (vertex.x, vertex.y)
            uv_layer.data[loop_index].uv = uv
    mesh.update()
    obj = bpy.data.objects.new(data["name"], mesh)
    bpy.context.collection.objects.link(obj)
    obj.select_set(True)
    return obj


def make_trolley():
    d = builder("SB_medical_trolley")
    # Two shallow enamel trays, corner posts, handle and four rubber casters.
    add_box(d, (0.0, 0.0, 0.30), (0.92, 0.50, 0.055), "faded_enamel")
    add_box(d, (0.0, 0.0, 0.83), (0.92, 0.50, 0.055), "faded_enamel")
    add_box(d, (-0.39, 0.0, 0.59), (0.045, 0.045, 0.58), "painted_metal")
    add_box(d, (0.39, 0.0, 0.59), (0.045, 0.045, 0.58), "painted_metal")
    add_box(d, (-0.39, -0.22, 0.59), (0.045, 0.045, 0.58), "painted_metal")
    add_box(d, (0.39, -0.22, 0.59), (0.045, 0.045, 0.58), "painted_metal")
    add_box(d, (0.0, 0.25, 0.98), (0.88, 0.035, 0.035), "painted_metal")
    for x in (-0.36, 0.36):
        for y in (-0.19, 0.19):
            add_cylinder(d, (x, y, 0.12), 0.105, 0.07, (0.0, 1.0, 0.0), "rubber", 8)
    add_box(d, (-0.30, -0.01, 0.34), (0.13, 0.10, 0.06), "warning_yellow")
    return d


def make_iv_stand():
    d = builder("SB_iv_stand")
    add_cylinder(d, (0.0, 0.0, 0.88), 0.022, 1.72, (0.0, 0.0, 1.0), "painted_metal", 8)
    add_cylinder(d, (0.0, 0.0, 0.08), 0.23, 0.045, (0.0, 0.0, 1.0), "faded_enamel", 8)
    for angle in (0.0, 90.0, 180.0, 270.0):
        a = math.radians(angle)
        x, y = 0.18 * math.cos(a), 0.18 * math.sin(a)
        add_box(d, (x * 0.5, y * 0.5, 0.055), (0.24, 0.045, 0.035), "painted_metal")
        add_cylinder(d, (x, y, 0.035), 0.045, 0.035, (0.0, 0.0, 1.0), "rubber", 8)
    add_box(d, (0.0, 0.0, 1.63), (0.36, 0.025, 0.025), "painted_metal")
    add_box(d, (-0.16, 0.0, 1.57), (0.025, 0.025, 0.13), "painted_metal")
    add_box(d, (0.16, 0.0, 1.57), (0.025, 0.025, 0.13), "painted_metal")
    add_box(d, (0.0, -0.035, 1.28), (0.16, 0.09, 0.22), "sterile_linen")
    return d


def make_wall_monitor():
    d = builder("SB_wall_monitor")
    add_box(d, (0.0, 0.0, 0.0), (0.72, 0.16, 0.52), "faded_enamel")
    add_box(d, (0.0, -0.09, 0.035), (0.58, 0.025, 0.34), "monitor_glass")
    add_box(d, (-0.26, -0.11, -0.19), (0.07, 0.025, 0.035), "warning_yellow")
    add_box(d, (-0.14, -0.11, -0.19), (0.07, 0.025, 0.035), "warning_yellow")
    for x in (0.25, 0.31):
        add_cylinder(d, (x, -0.105, -0.18), 0.022, 0.025, (0.0, 1.0, 0.0), "painted_metal", 8)
    add_box(d, (0.0, 0.11, -0.08), (0.15, 0.12, 0.08), "painted_metal")
    return d


def main():
    args = args_after_separator()
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete(use_global=False)
    for data in (bpy.data.meshes, bpy.data.curves, bpy.data.materials):
        for item in list(data):
            if item.users == 0:
                data.remove(item)
    for data in (make_trolley(), make_iv_stand(), make_wall_monitor()):
        finish_object(data)
    bpy.ops.object.select_all(action="SELECT")
    output = os.path.abspath(args.output)
    os.makedirs(os.path.dirname(output), exist_ok=True)
    # Reuse the repository exporter so all geometry follows one exact schema.
    exporter = os.path.join(os.path.dirname(__file__), "export_sbmesh.py")
    blend_path = os.path.join(os.path.dirname(output), "relay_props.blend")
    bpy.ops.wm.save_as_mainfile(filepath=blend_path)
    namespace = {"__file__": exporter, "__name__": "sb_blender_exporter"}
    with open(exporter, "r", encoding="utf-8") as handle:
        code = compile(handle.read(), exporter, "exec")
    exec(code, namespace)
    # The exporter parses CLI arguments from sys.argv after '--'.
    if "--" not in sys.argv:
        sys.argv.extend(["--", "--output", output])
    elif "--output" not in sys.argv[sys.argv.index("--") + 1:]:
        sys.argv.extend(["--output", output])
    namespace["main"]()


if __name__ == "__main__":
    main()
