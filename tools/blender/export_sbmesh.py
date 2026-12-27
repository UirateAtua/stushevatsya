"""Export selected Blender mesh objects to Signal Below's cooked-source format.

Run from Blender 3.6+ / 4.x:
  blender --background relay_props.blend --python tools/blender/export_sbmesh.py -- \
      --output level_assets/blender/relay_props.sbmesh.json

Select one or more mesh objects. Their object names are preserved. Material names
must match a generated 64x64 texture in tools/gen_textures.py. The exporter bakes
object rotation/scale into local vertices, leaves object translation for the level
JSON placement, triangulates polygons, exports active UVs, and converts Blender's
Z-up axes to the game's Y-up axes. Blender is not required by the game at runtime.
"""
import argparse
import json
import math
import os
import sys

import bpy
from mathutils import Vector


def arguments():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True)
    return parser.parse_args(argv)


def game_vector(vector):
    # Blender (X, Y, Z-up) -> game (X, Y-up, -Z-forward).
    return [float(vector.x), float(vector.z), float(-vector.y)]


def material_name(obj, mesh, material_index):
    material = None
    if 0 <= material_index < len(mesh.materials):
        material = mesh.materials[material_index]
    if material is None and 0 <= material_index < len(obj.material_slots):
        material = obj.material_slots[material_index].material
    if material is None:
        raise RuntimeError("{} has a face without a material".format(obj.name))
    name = material.name
    if name.startswith("SB_"):
        name = name[3:]
    return name


def export_object(obj, depsgraph):
    evaluated = obj.evaluated_get(depsgraph)
    mesh = evaluated.to_mesh(preserve_all_data_layers=True, depsgraph=depsgraph)
    try:
        mesh.calc_loop_triangles()
        uv_layer = mesh.uv_layers.active
        # Bake object rotation and scale into local vertices, but deliberately
        # omit translation because level JSON supplies the placement.
        transform = evaluated.matrix_world.to_3x3().copy()
        determinant = transform.determinant()
        if abs(determinant) < 1e-8:
            raise RuntimeError("{} has a singular object transform".format(obj.name))
        normal_transform = transform.inverted().transposed()
        mirrored = determinant < 0.0
        triangles = []
        for triangle in mesh.loop_triangles:
            polygon = mesh.polygons[triangle.polygon_index]
            loop_indices = triangle.loops
            if mirrored:
                loop_indices = (loop_indices[0], loop_indices[2], loop_indices[1])
            vertices = []
            uvs = []
            for loop_index in loop_indices:
                loop = mesh.loops[loop_index]
                local = transform @ mesh.vertices[loop.vertex_index].co
                vertices.append(game_vector(local))
                if uv_layer is not None:
                    uvs.append([float(uv_layer.data[loop_index].uv.x),
                                float(uv_layer.data[loop_index].uv.y)])
                else:
                    point = vertices[-1]
                    uvs.append([point[0], point[2]])
            normal = normal_transform @ polygon.normal
            game_normal = Vector((normal.x, normal.z, -normal.y)).normalized()
            triangles.append({
                "material": material_name(obj, mesh, polygon.material_index),
                "vertices": vertices,
                "normal": [float(game_normal.x), float(game_normal.y), float(game_normal.z)],
                "uvs": uvs,
            })
        if not triangles:
            raise RuntimeError("{} has no triangles".format(obj.name))
        return {"name": obj.name, "triangles": triangles}
    finally:
        evaluated.to_mesh_clear()


def main():
    args = arguments()
    selected = sorted((obj for obj in bpy.context.selected_objects if obj.type == "MESH"),
                      key=lambda obj: obj.name)
    if not selected:
        raise SystemExit("Select at least one mesh object before exporting")
    depsgraph = bpy.context.evaluated_depsgraph_get()
    payload = {
        "format": "SBMESH",
        "version": 1,
        "coordinate_system": "signal-below-y-up",
        "objects": [export_object(obj, depsgraph) for obj in selected],
    }
    output = os.path.abspath(args.output)
    os.makedirs(os.path.dirname(output), exist_ok=True)
    temp = output + ".tmp"
    with open(temp, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(payload, handle, indent=2, sort_keys=True)
        handle.write("\n")
    os.replace(temp, output)
    print("Exported {} Blender mesh objects to {}".format(len(selected), output))


if __name__ == "__main__":
    main()
