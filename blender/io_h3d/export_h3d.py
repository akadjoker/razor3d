"""
Export selected mesh object(s) from Blender to razor3d's .h3d format,
version 300 (lightmap-capable). Static meshes only — no SKEL/SKIN writing,
per the project plan (skeleton/animation export is a separate future pass).

UV channel convention: uv_layers[0] -> diffuse UV; uv_layers[1] (any name,
the bake workflow this addon targets names it "Lightmap") -> LMUV. No
second UV layer = no LMUV chunk, matching the engine's own optional-chunk
convention (scene/src/MeshLoader.cpp).

Material kind/texture detection walks the Principled BSDF node graph by
node ROLE (which socket an Image Texture feeds, which UV Map node it's
wired through) rather than hardcoded names — see _detect_material.
"""

import os
import re
import bpy
import mathutils

from .format import (
    MESH_MAGIC, VERSION_LIGHTMAP,
    CHUNK_MATS, CHUNK_BUFF, CHUNK_VRTS, CHUNK_IDXS, CHUNK_LMUV,
    MAT_KIND_BASIC, MAT_KIND_PBR,
    write_u32, write_f32, write_u8, write_cstring, ChunkWriter,
)


def save(context, filepath, use_selection=True):
    objs = [o for o in (context.selected_objects if use_selection else context.scene.objects)
            if o.type == 'MESH']
    if not objs:
        print("io_h3d: no mesh objects to export")
        return {'CANCELLED'}

    base_dir = os.path.dirname(filepath)
    depsgraph = context.evaluated_depsgraph_get()

    with open(filepath, 'wb') as f:
        write_u32(f, MESH_MAGIC)
        write_u32(f, VERSION_LIGHTMAP)

        all_surfaces = []  # (verts, indices, lmuvs, material_index)
        all_materials = []  # blender Material, in export order
        mat_to_index = {}

        for obj in objs:
            eval_obj = obj.evaluated_get(depsgraph)
            mesh = eval_obj.to_mesh()
            try:
                mesh.calc_loop_triangles()
                if hasattr(mesh, "calc_normals_split"):
                    try:
                        mesh.calc_normals_split()
                    except Exception:
                        pass

                has_lmuv = len(mesh.uv_layers) >= 2
                # bake each object's world transform into its exported
                # geometry — multiple selected objects merge into one
                # shared .h3d/coordinate space this way (MeshInstance
                # applies its own transform separately at runtime; a mesh
                # ASSET's own vertex data should already be in whatever
                # single space this file's caller expects it in)
                world = obj.matrix_world
                normal_mat = world.to_3x3().inverted_safe().transposed()
                mesh_mats = mesh.materials if mesh.materials else [None]
                for slot in range(len(mesh_mats)):
                    mat = mesh_mats[slot]
                    if mat not in mat_to_index:
                        mat_to_index[mat] = len(all_materials)
                        all_materials.append(mat)
                    verts, indices, lmuvs = _collect_surface(mesh, slot, has_lmuv, world, normal_mat)
                    if not indices:
                        continue
                    all_surfaces.append((verts, indices, lmuvs, mat_to_index[mat]))
            finally:
                eval_obj.to_mesh_clear()

        _write_materials(f, all_materials, base_dir)
        for verts, indices, lmuvs, mat_idx in all_surfaces:
            _write_buffer(f, verts, indices, lmuvs, mat_idx)

    print(f"io_h3d: wrote '{filepath}' — {len(all_surfaces)} surface(s), "
          f"{len(all_materials)} material(s)")
    return {'FINISHED'}


def _corner_normal(mesh, tri, corner_i):
    loop_i = tri.loops[corner_i]
    if hasattr(mesh, 'corner_normals'):
        try:
            return mathutils.Vector(mesh.corner_normals[loop_i].vector)
        except Exception:
            pass
    if hasattr(tri, 'split_normals'):
        try:
            return mathutils.Vector(tri.split_normals[corner_i])
        except Exception:
            pass
    return mathutils.Vector(mesh.loops[loop_i].normal)


def _collect_surface(mesh, material_slot, has_lmuv, world, normal_mat):
    uv_layer = mesh.uv_layers[0].data if mesh.uv_layers else None
    lm_layer = mesh.uv_layers[1].data if has_lmuv else None

    verts = []
    lmuvs = [] if has_lmuv else None
    indices = []
    key_to_local = {}

    for tri in mesh.loop_triangles:
        if tri.material_index != material_slot:
            continue
        for c in range(3):
            loop_i = tri.loops[c]
            vidx = mesh.loops[loop_i].vertex_index
            pos = tuple(world @ mesh.vertices[vidx].co)
            normal = tuple((normal_mat @ _corner_normal(mesh, tri, c)).normalized())
            uv = tuple(uv_layer[loop_i].uv) if uv_layer else (0.0, 0.0)
            uv2 = tuple(lm_layer[loop_i].uv) if lm_layer else None

            key = (vidx, round(uv[0], 6), round(uv[1], 6))
            local = key_to_local.get(key)
            if local is None:
                local = len(verts)
                key_to_local[key] = local
                verts.append((pos, normal, uv))
                if has_lmuv:
                    lmuvs.append(uv2 if uv2 else (0.0, 0.0))
            indices.append(local)

    return verts, indices, lmuvs


_SAFE_NAME_RE = re.compile(r"[^A-Za-z0-9_.-]+")


def _export_image(image, base_dir, fallback_stem):
    if image is None:
        return ''
    stem = os.path.splitext(image.name)[0] or fallback_stem
    name = _SAFE_NAME_RE.sub('_', stem) + '.png'
    target = os.path.join(base_dir, name)
    try:
        prev_format = image.file_format
        image.file_format = 'PNG'
        image.filepath_raw = target
        image.save()
        image.file_format = prev_format
    except Exception as e:
        print(f"io_h3d: failed to export texture '{image.name}': {e}")
        return ''
    return name


def _find_uv_map_name(node, links_into, visited=None):
    """Walk backward from `node`'s Vector input to find the UV Map node
    feeding it (if any), returning its uv_map name or None."""
    if visited is None:
        visited = set()
    if node.name in visited:
        return None
    visited.add(node.name)

    vec_input = node.inputs.get("Vector")
    if vec_input is None or not vec_input.is_linked:
        return None
    for link in vec_input.links:
        src = link.from_node
        if src.type == 'UVMAP':
            return src.uv_map
        # walk through intermediate nodes (e.g. Mapping)
        found = _find_uv_map_name(src, links_into, visited)
        if found:
            return found
    return None


def _image_node_for_socket(socket):
    """Given an input socket (e.g. Base Color, Normal), walk its link back
    to the Image Texture node feeding it, if any (possibly through a
    Normal Map node for the Normal socket)."""
    if not socket.is_linked:
        return None
    src = socket.links[0].from_node
    if src.type == 'TEX_IMAGE':
        return src
    if src.type == 'NORMAL_MAP':
        color_in = src.inputs.get("Color")
        if color_in and color_in.is_linked:
            n = color_in.links[0].from_node
            if n.type == 'TEX_IMAGE':
                return n
    return None


def _detect_material(mat):
    """Returns (kind, extra0, extra1, diffuse_tex_node, normal_tex_node,
    lightmap_tex_node) by walking the Principled BSDF node graph — texture
    ROLE decides which is which, not node/image naming."""
    result = {
        'kind': MAT_KIND_BASIC, 'extra0': 0.0, 'extra1': 0.0,
        'diffuse_node': None, 'normal_node': None, 'lightmap_node': None,
    }
    if mat is None or not mat.use_nodes or mat.node_tree is None:
        return result

    nodes = mat.node_tree.nodes
    bsdf = nodes.get("Principled BSDF")
    if bsdf is None:
        return result

    result['diffuse_node'] = _image_node_for_socket(bsdf.inputs.get("Base Color"))
    normal_node = _image_node_for_socket(bsdf.inputs.get("Normal"))
    result['normal_node'] = normal_node
    if normal_node is not None:
        result['kind'] = MAT_KIND_PBR
        result['extra0'] = bsdf.inputs["Metallic"].default_value
        result['extra1'] = bsdf.inputs["Roughness"].default_value

    # lightmap: any Image Texture node in the tree whose Vector input
    # traces back to a UV Map node named "Lightmap" (case-insensitive) —
    # matches this addon's own import/bake-workflow convention.
    for node in nodes:
        if node.type != 'TEX_IMAGE':
            continue
        uv_name = _find_uv_map_name(node, None)
        if uv_name and uv_name.lower() == 'lightmap':
            result['lightmap_node'] = node
            break

    return result


def _write_materials(f, materials, base_dir):
    with ChunkWriter(f, CHUNK_MATS):
        write_u32(f, len(materials))
        for i, mat in enumerate(materials):
            name = mat.name if mat else f"material{i}"
            write_cstring(f, name)

            diffuse = tuple(mat.diffuse_color[:3]) if mat else (1.0, 1.0, 1.0)
            for v in diffuse:
                write_f32(f, v)
            for v in (0.0, 0.0, 0.0):  # specular RGB — not modeled in Blender's Principled node the same way
                write_f32(f, v)
            write_f32(f, 32.0)  # shininess — no direct Principled equivalent, engine default

            info = _detect_material(mat)
            diffuse_tex = info['diffuse_node']
            if diffuse_tex is not None and diffuse_tex.image is not None:
                tex_name = _export_image(diffuse_tex.image, base_dir, f"{name}_diffuse")
                write_u8(f, 1)
                write_cstring(f, tex_name)
            else:
                write_u8(f, 0)

            write_u8(f, info['kind'])
            write_f32(f, info['extra0'])
            write_f32(f, info['extra1'])
            normal_tex = info['normal_node']
            normal_name = ''
            if normal_tex is not None and normal_tex.image is not None:
                normal_name = _export_image(normal_tex.image, base_dir, f"{name}_normal")
            write_cstring(f, normal_name)

            lightmap_tex = info['lightmap_node']
            lightmap_name = ''
            if lightmap_tex is not None and lightmap_tex.image is not None:
                lightmap_name = _export_image(lightmap_tex.image, base_dir, f"{name}_lightmap")
            write_cstring(f, lightmap_name)


def _write_buffer(f, verts, indices, lmuvs, material_index):
    with ChunkWriter(f, CHUNK_BUFF):
        write_u32(f, material_index)
        write_u32(f, 0)  # flags — static only, no skinning in this exporter

        with ChunkWriter(f, CHUNK_VRTS):
            write_u32(f, len(verts))
            for pos, normal, uv in verts:
                for v in pos:
                    write_f32(f, v)
                for v in normal:
                    write_f32(f, v)
                for v in uv:
                    write_f32(f, v)

        with ChunkWriter(f, CHUNK_IDXS):
            write_u32(f, len(indices))
            for idx in indices:
                write_u32(f, idx)

        if lmuvs is not None:
            with ChunkWriter(f, CHUNK_LMUV):
                write_u32(f, len(lmuvs))
                for uv in lmuvs:
                    write_f32(f, uv[0])
                    write_f32(f, uv[1])
