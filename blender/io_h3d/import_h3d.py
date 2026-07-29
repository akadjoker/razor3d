"""
Import a razor3d .h3d mesh (versions 100/200/300, static or skinned) into
Blender. Ported from the reference importer at
/media/projectos/projects/blender/io_mesh_custom/import_mesh.py, with three
real gaps fixed while porting (see the project plan): version-gated MATS
fields, LMUV (lightmap UV2) support, real bone placement (was a fixed
(0,0,0)->(0,0.1,0) stub), and actual image-texture node wiring (was
diffuse_color only).
"""

import os
import bpy
import mathutils

from .format import (
    MESH_MAGIC, VERSION_MATKIND, VERSION_LIGHTMAP,
    CHUNK_MATS, CHUNK_SKEL, CHUNK_BUFF, CHUNK_VRTS, CHUNK_IDXS, CHUNK_SKIN, CHUNK_LMUV,
    MAT_KIND_REFLECTIVE, MAT_KIND_PBR,
    read_u32, read_i32, read_f32, read_u8, read_cstring,
)


def load(context, filepath):
    base_dir = os.path.dirname(filepath)

    with open(filepath, 'rb') as f:
        magic = read_u32(f)
        if magic != MESH_MAGIC:
            print(f"io_h3d: '{filepath}' is not a mesh file (bad magic)")
            return {'CANCELLED'}
        version = read_u32(f)

        materials = []
        bones = []
        meshes = []

        while True:
            head = f.read(8)
            if len(head) < 8:
                break
            chunk_id, chunk_len = _unpack_head(head)
            chunk_end = f.tell() + chunk_len

            if chunk_id == CHUNK_MATS:
                materials = _read_materials(f, version)
            elif chunk_id == CHUNK_SKEL:
                bones = _read_skeleton(f)
            elif chunk_id == CHUNK_BUFF:
                meshes.append(_read_buffer(f, chunk_end))

            f.seek(chunk_end)  # resync regardless of what the handler consumed

    _build_blender_data(context, meshes, materials, bones, base_dir)
    return {'FINISHED'}


def _unpack_head(head):
    import struct
    return struct.unpack('<II', head)


def _read_materials(f, version):
    count = read_u32(f)
    mats = []
    for _ in range(count):
        m = {
            'name': read_cstring(f),
            'diffuse': (read_f32(f), read_f32(f), read_f32(f)),
            'specular': (read_f32(f), read_f32(f), read_f32(f)),
            'shininess': read_f32(f),
            'textures': [],
            'kind': 0,
            'extra0': 0.0,
            'extra1': 0.0,
            'normal_map': '',
            'lightmap_texture': '',
        }
        tex_count = read_u8(f)
        for _ in range(tex_count):
            m['textures'].append(read_cstring(f))
        if version >= VERSION_MATKIND:
            m['kind'] = read_u8(f)
            m['extra0'] = read_f32(f)
            m['extra1'] = read_f32(f)
            m['normal_map'] = read_cstring(f)
        if version >= VERSION_LIGHTMAP:
            m['lightmap_texture'] = read_cstring(f)
        mats.append(m)
    return mats


def _read_skeleton(f):
    count = read_u32(f)
    bones = []
    for _ in range(count):
        name = read_cstring(f)
        parent = read_i32(f)
        local = [read_f32(f) for _ in range(16)]
        inv_bind = [read_f32(f) for _ in range(16)]
        bones.append({'name': name, 'parent': parent, 'local': local, 'inv_bind': inv_bind})
    return bones


def _read_buffer(f, chunk_end):
    mesh = {'material_idx': read_u32(f), 'flags': read_u32(f)}
    while f.tell() < chunk_end:
        head = f.read(8)
        if len(head) < 8:
            break
        sub_id, sub_len = _unpack_head(head)
        sub_end = f.tell() + sub_len

        if sub_id == CHUNK_VRTS:
            mesh['vertices'] = _read_vertices(f)
        elif sub_id == CHUNK_IDXS:
            mesh['indices'] = _read_indices(f)
        elif sub_id == CHUNK_SKIN:
            mesh['skin'] = _read_skin(f)
        elif sub_id == CHUNK_LMUV:
            mesh['lmuv'] = _read_lmuv(f)

        f.seek(sub_end)
    return mesh


def _read_vertices(f):
    n = read_u32(f)
    return [
        {
            'pos': (read_f32(f), read_f32(f), read_f32(f)),
            'normal': (read_f32(f), read_f32(f), read_f32(f)),
            'uv': (read_f32(f), read_f32(f)),
        }
        for _ in range(n)
    ]


def _read_indices(f):
    n = read_u32(f)
    return [read_u32(f) for _ in range(n)]


def _read_skin(f):
    n = read_u32(f)
    return [
        {'bone_ids': [read_u8(f) for _ in range(4)], 'weights': [read_f32(f) for _ in range(4)]}
        for _ in range(n)
    ]


def _read_lmuv(f):
    n = read_u32(f)
    return [(read_f32(f), read_f32(f)) for _ in range(n)]


def _mat4_from_floats16(vals):
    # engine layout is column-major OpenGL (vals[col*4+row]) — see
    # scene/include/scene/Math.hpp's Mat4 union comment. mathutils.Matrix
    # is indexed [row][col], so this is a transpose, not a straight reshape.
    m = mathutils.Matrix.Identity(4)
    for col in range(4):
        for row in range(4):
            m[row][col] = vals[col * 4 + row]
    return m


def _load_image(base_dir, name):
    if not name:
        return None
    path = os.path.join(base_dir, name)
    if not os.path.isfile(path):
        print(f"io_h3d: texture '{name}' not found next to the .h3d, skipping")
        return None
    try:
        return bpy.data.images.load(path, check_existing=True)
    except RuntimeError as e:
        print(f"io_h3d: failed to load texture '{path}': {e}")
        return None


def _build_material(mat_data, base_dir):
    mat = bpy.data.materials.new(name=mat_data['name'])
    mat.diffuse_color = (*mat_data['diffuse'], 1.0)
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    links = mat.node_tree.links
    bsdf = nodes.get("Principled BSDF")
    if bsdf is None:
        return mat  # unexpected node-tree shape; leave as a plain color material

    bsdf.inputs["Roughness"].default_value = 1.0 - min(max(mat_data['shininess'] / 128.0, 0.0), 1.0)
    if mat_data['kind'] == MAT_KIND_PBR:
        bsdf.inputs["Metallic"].default_value = mat_data['extra0']
        bsdf.inputs["Roughness"].default_value = mat_data['extra1']
    elif mat_data['kind'] == MAT_KIND_REFLECTIVE:
        bsdf.inputs["Metallic"].default_value = mat_data['extra0']

    x = -600
    if mat_data['textures']:
        img = _load_image(base_dir, mat_data['textures'][0])
        if img:
            tex_node = nodes.new("ShaderNodeTexImage")
            tex_node.image = img
            tex_node.location = (x, 300)
            uv_node = nodes.new("ShaderNodeUVMap")
            uv_node.uv_map = "UVMap"
            uv_node.location = (x - 300, 300)
            links.new(uv_node.outputs["UV"], tex_node.inputs["Vector"])
            links.new(tex_node.outputs["Color"], bsdf.inputs["Base Color"])

    if mat_data['normal_map']:
        img = _load_image(base_dir, mat_data['normal_map'])
        if img:
            img.colorspace_settings.name = 'Non-Color'
            tex_node = nodes.new("ShaderNodeTexImage")
            tex_node.image = img
            tex_node.location = (x, 0)
            nmap_node = nodes.new("ShaderNodeNormalMap")
            nmap_node.location = (x + 300, 0)
            links.new(tex_node.outputs["Color"], nmap_node.inputs["Color"])
            links.new(nmap_node.outputs["Normal"], bsdf.inputs["Normal"])

    if mat_data['lightmap_texture']:
        img = _load_image(base_dir, mat_data['lightmap_texture'])
        if img:
            # left UNCONNECTED on purpose — this is baked GI the runtime
            # samples itself via a second UV channel; wiring it into the
            # Blender preview shader would double-apply lighting. Present
            # in the node tree so the user can see/re-bake against it.
            tex_node = nodes.new("ShaderNodeTexImage")
            tex_node.image = img
            tex_node.location = (x, -300)
            uv_node = nodes.new("ShaderNodeUVMap")
            uv_node.uv_map = "Lightmap"
            uv_node.location = (x - 300, -300)
            links.new(uv_node.outputs["UV"], tex_node.inputs["Vector"])

    return mat


def _build_armature(context, bones):
    armature_data = bpy.data.armatures.new("Armature")
    armature_obj = bpy.data.objects.new("Armature", armature_data)
    context.collection.objects.link(armature_obj)

    context.view_layer.objects.active = armature_obj
    bpy.ops.object.mode_set(mode='EDIT')

    edit_bones = []
    for bone_data in bones:
        eb = armature_data.edit_bones.new(bone_data['name'])
        # bind-pose world matrix = inverse(inverseBindPose) — independent of
        # processing order, unlike accumulating `local` through the parent
        # chain, which would need a topological sort first (file order
        # isn't guaranteed parent-before-child, per Skeleton.hpp's own doc
        # comment about finalize() building an evaluation order at runtime).
        world = _mat4_from_floats16(bone_data['inv_bind']).inverted()
        eb.matrix = world
        eb.length = 0.1  # arbitrary display length; head/orientation are the real data
        edit_bones.append(eb)

    for i, bone_data in enumerate(bones):
        p = bone_data['parent']
        if 0 <= p < len(edit_bones):
            edit_bones[i].parent = edit_bones[p]
            edit_bones[i].use_connect = False  # keep our own absolute head position

    bpy.ops.object.mode_set(mode='OBJECT')
    return armature_obj


def _build_vertex_groups(obj, skin_data, bones):
    for bone_data in bones:
        obj.vertex_groups.new(name=bone_data['name'])
    for vert_idx, skin in enumerate(skin_data):
        for i in range(4):
            weight = skin['weights'][i]
            if weight <= 0.001:
                continue
            bone_idx = skin['bone_ids'][i]
            if bone_idx < len(bones):
                obj.vertex_groups[bone_idx].add([vert_idx], weight, 'REPLACE')


def _build_blender_data(context, meshes, materials, bones, base_dir):
    armature_obj = _build_armature(context, bones) if bones else None

    bl_materials = [_build_material(m, base_dir) for m in materials]

    for i, mesh_data in enumerate(meshes):
        name = f"Mesh_{i:03d}"
        mesh = bpy.data.meshes.new(name)
        obj = bpy.data.objects.new(name, mesh)
        context.collection.objects.link(obj)

        verts = [v['pos'] for v in mesh_data['vertices']]
        indices = mesh_data.get('indices', [])
        faces = [tuple(indices[j:j + 3]) for j in range(0, len(indices), 3)]
        mesh.from_pydata(verts, [], faces)
        mesh.shade_smooth()  # per-vertex normals from the file aren't preserved
        # exactly (Blender 4.1+ dropped the custom-split-normals API this
        # importer used to rely on) — smooth shading is the closest cheap
        # equivalent; the runtime recomputes tangents on load regardless.

        uv_layer = mesh.uv_layers.new(name="UVMap")
        for poly in mesh.polygons:
            for loop_idx in poly.loop_indices:
                vert_idx = mesh.loops[loop_idx].vertex_index
                uv_layer.data[loop_idx].uv = mesh_data['vertices'][vert_idx]['uv']

        if 'lmuv' in mesh_data:
            lm_layer = mesh.uv_layers.new(name="Lightmap")
            lmuv = mesh_data['lmuv']
            for poly in mesh.polygons:
                for loop_idx in poly.loop_indices:
                    vert_idx = mesh.loops[loop_idx].vertex_index
                    if vert_idx < len(lmuv):
                        lm_layer.data[loop_idx].uv = lmuv[vert_idx]

        if mesh_data['material_idx'] < len(bl_materials):
            mesh.materials.append(bl_materials[mesh_data['material_idx']])

        mesh.update()

        if 'skin' in mesh_data and armature_obj:
            _build_vertex_groups(obj, mesh_data['skin'], bones)
            obj.parent = armature_obj
            mod = obj.modifiers.new(name="Armature", type='ARMATURE')
            mod.object = armature_obj
