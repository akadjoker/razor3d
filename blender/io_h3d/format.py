"""
Binary layout constants + read/write helpers for razor3d's .h3d mesh
format. Mirrors scene/src/MeshLoader.cpp (static path, versions 100/200/300)
and scene/src/SkinnedMesh.cpp (SKEL/SKIN, version-agnostic) byte-for-byte —
see those two files if this ever needs re-deriving from scratch.
"""

import struct

MESH_MAGIC = 0x4D455348  # "MESH"

VERSION_BASE = 100     # name/diffuse/specular/shininess/textures only
VERSION_MATKIND = 200  # + kind/extra0/extra1/normal_map per material
VERSION_LIGHTMAP = 300  # + lightmap_texture per material, optional LMUV chunk

CHUNK_MATS = 0x4D415453  # "MATS"
CHUNK_SKEL = 0x534B454C  # "SKEL"
CHUNK_BUFF = 0x42554646  # "BUFF"
CHUNK_VRTS = 0x56525453  # "VRTS"
CHUNK_IDXS = 0x49445853  # "IDXS"
CHUNK_SKIN = 0x534B494E  # "SKIN"
CHUNK_LMUV = 0x4C4D5556  # "LMUV"

BUFFER_FLAG_SKINNED = 1 << 0

MAT_KIND_BASIC = 0
MAT_KIND_REFLECTIVE = 1
MAT_KIND_PBR = 2


# ── reads ──

def read_u32(f):
    return struct.unpack('<I', f.read(4))[0]


def read_i32(f):
    return struct.unpack('<i', f.read(4))[0]


def read_f32(f):
    return struct.unpack('<f', f.read(4))[0]


def read_u8(f):
    return struct.unpack('<B', f.read(1))[0]


def read_cstring(f):
    chars = []
    while True:
        c = f.read(1)
        if c == b'\0' or len(c) == 0:
            break
        chars.append(c)
    return b''.join(chars).decode('utf-8', errors='replace')


# ── writes ──

def write_u32(f, v):
    f.write(struct.pack('<I', v))


def write_i32(f, v):
    f.write(struct.pack('<i', v))


def write_f32(f, v):
    f.write(struct.pack('<f', v))


def write_u8(f, v):
    f.write(struct.pack('<B', v))


def write_cstring(f, s):
    f.write(s.encode('utf-8'))
    f.write(b'\0')


class ChunkWriter:
    """[u32 id][u32 length-placeholder] now, patched with the real length
    once the payload is written — mirrors MeshLoader.cpp's beginChunk/
    endChunk pair exactly (same reason: chunk length isn't known upfront)."""

    def __init__(self, f, chunk_id):
        self.f = f
        self.f.write(struct.pack('<I', chunk_id))
        self._len_pos = self.f.tell()
        self.f.write(struct.pack('<I', 0))
        self._start = self.f.tell()

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        if exc_type is not None:
            return False
        end = self.f.tell()
        self.f.seek(self._len_pos)
        self.f.write(struct.pack('<I', end - self._start))
        self.f.seek(end)
        return False
