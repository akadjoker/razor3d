#include "scene/MeshLoader.hpp"
#include "scene/AssetManager.hpp"
#include "scene/ByteArray.hpp"
#include "scene/Filesystem.hpp"
#include "scene/Material.hpp"
#include "scene/ReflectiveMaterial.hpp"
#include "scene/PBRMaterial.hpp"
#include "scene/Mesh.hpp"
#include <coregl/gl_log.hpp>
#include <algorithm>
#include <unordered_map>
#include <fstream>
#include <cstdio>

// chunk ids — must match exporter/src/MeshFormat.hpp
static const u32 kMeshMagic = 0x4D455348; // "MESH"
// exporter's MESH_VERSION is 100 ("v1.00", no per-material kind/PBR
// fields); 200 adds kind/extra0/extra1/normal_map to every MATS entry;
// 300 adds a per-material lightmap_texture name plus an optional nested
// LMUV chunk inside BUFF (lightmap UV2, one Vec2 per vertex)
static const u32 kMeshVersion2 = 200;
static const u32 kMeshVersion3 = 300;
static const u32 kChunkMats = 0x4D415453; // "MATS"
static const u32 kChunkBuff = 0x42554646; // "BUFF"
static const u32 kChunkVrts = 0x56525453; // "VRTS"
static const u32 kChunkIdxs = 0x49445853; // "IDXS"
static const u32 kChunkSkel = 0x534B454C; // "SKEL"
static const u32 kChunkLmuv = 0x4C4D5556; // "LMUV"

// the file stores null-terminated strings (ByteArray::readString is
// length-prefixed, so read byte by byte here)
static bool readCString(scene::ByteArray& in, std::string& out)
{
    out.clear();
    gl::u8 c;
    while (in.readU8(c))
    {
        if (c == 0) return true;
        out.push_back((char)c);
    }
    return false;
}

static bool readVec3(scene::ByteArray& in, Vec3& v)
{
    return in.readF32(v.x) && in.readF32(v.y) && in.readF32(v.z);
}

static bool parseMaterials(scene::ByteArray& in, std::vector<MeshLoader::MaterialDesc>& out, u32 version)
{
    u32 count = 0;
    if (!in.readU32(count)) return false;
    for (u32 i = 0; i < count; ++i)
    {
        MeshLoader::MaterialDesc mat;
        if (!readCString(in, mat.name)) return false;
        if (!readVec3(in, mat.diffuse)) return false;
        if (!readVec3(in, mat.specular)) return false;
        if (!in.readF32(mat.shininess)) return false;
        gl::u8 texCount = 0;
        if (!in.readU8(texCount)) return false;
        for (gl::u8 t = 0; t < texCount; ++t)
        {
            std::string tex;
            if (!readCString(in, tex)) return false;
            mat.textures.push_back(tex);
        }
        if (version >= kMeshVersion2)
        {
            gl::u8 kind = 0;
            if (!in.readU8(kind)) return false;
            mat.kind = (int)kind;
            if (!in.readF32(mat.extra0)) return false;
            if (!in.readF32(mat.extra1)) return false;
            if (!readCString(in, mat.normal_map)) return false;
        }
        if (version >= kMeshVersion3)
        {
            if (!readCString(in, mat.lightmap_texture)) return false;
        }
        out.push_back(mat);
    }
    return true;
}

static std::string dirOf(const std::string& path)
{
    auto slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

// turns the parsed MaterialDesc list into real, ready-to-render Material*
// with textures loaded — so `instance->set_mesh(mesh)` alone is already
// correctly textured, no per-app material-building loop needed (mirrors
// SkinnedMesh::load()'s own buildMaterials).
static void buildMaterials(const std::string& path, const std::vector<MeshLoader::MaterialDesc>& descs,
                           Mesh& out)
{
    const std::string dir = dirOf(path);
    std::vector<Material*> mats;
    mats.reserve(descs.size());
    for (const MeshLoader::MaterialDesc& d : descs)
    {
        Material* mat = nullptr;
        if (d.kind == 1)
        {
            ReflectiveMaterial* refl = new ReflectiveMaterial(d.diffuse);
            refl->reflectivity = d.extra0;
            mat = refl;
        }
        else if (d.kind == 2)
        {
            PBRMaterial* pbr = new PBRMaterial(d.diffuse);
            pbr->metallic = d.extra0;
            pbr->roughness = d.extra1;
            if (!d.normal_map.empty())
            {
                std::string normalPath = dir + d.normal_map;
                pbr->normal_map = assets::AssetManager::instance().loadTexture(d.normal_map.c_str(),
                                                                                normalPath.c_str());
            }
            mat = pbr;
        }
        else
        {
            mat = new Material(d.diffuse);
        }
        mat->specular = d.specular.x;
        mat->shininess = d.shininess;
        if (!d.textures.empty())
        {
            std::string texPath = dir + d.textures[0];
            mat->diffuse = assets::AssetManager::instance().loadTexture(d.textures[0].c_str(),
                                                                        texPath.c_str());
        }
        if (!d.lightmap_texture.empty())
        {
            std::string lmPath = dir + d.lightmap_texture;
            mat->lightmap = assets::AssetManager::instance().loadTexture(d.lightmap_texture.c_str(),
                                                                         lmPath.c_str());
        }
        mats.push_back(mat);
    }
    out.set_owned_materials(std::move(mats));
}

// one BUFF chunk = one surface, appended to the accumulated arrays
static bool parseBuffer(scene::ByteArray& in, u32 chunkEnd, std::vector<MeshVertex>& verts,
                        std::vector<u32>& indices, std::vector<Vec2>& lmuvs, bool& hasAnyLmuv,
                        Mesh& mesh)
{
    u32 materialIndex = 0, flags = 0;
    if (!in.readU32(materialIndex) || !in.readU32(flags)) return false;

    const u32 baseVertex = (u32)verts.size();
    const u32 firstIndex = (u32)indices.size();
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    std::vector<Vec2> localLmuv; // only filled if this BUFF has a nested LMUV chunk

    while (in.cursor() + 8 <= chunkEnd)
    {
        u32 id = 0, length = 0;
        if (!in.readU32(id) || !in.readU32(length)) return false;
        const u32 subEnd = in.cursor() + length;

        if (id == kChunkVrts)
        {
            u32 n = 0;
            if (!in.readU32(n)) return false;

            // one bulk read for all n*8 floats (pos3+normal3+uv2), instead
            // of 8 separate ByteArray calls per vertex — the file layout
            // isn't the MeshVertex layout (no tangent, packed differently),
            // so we unpack after, but the read itself is a single memcpy
            std::vector<float> raw((size_t)n * 8);
            if (!in.readF32Array(raw.data(), n * 8)) return false;

            const size_t base = verts.size();
            verts.resize(base + n);
            for (u32 i = 0; i < n; ++i)
            {
                const float* r = &raw[(size_t)i * 8];
                MeshVertex& v = verts[base + i];
                v.position = Vec3(r[0], r[1], r[2]);
                v.normal = Vec3(r[3], r[4], r[5]);
                v.tangent = Vec4(1.f, 0.f, 0.f, 1.f); // recomputed after load
                v.uv = Vec2(r[6], r[7]);
                mn = mn.Min(v.position);
                mx = mx.Max(v.position);
            }
        }
        else if (id == kChunkIdxs)
        {
            u32 n = 0;
            if (!in.readU32(n)) return false;

            const size_t base = indices.size();
            indices.resize(base + n);
            if (!in.readU32Array(indices.data() + base, n)) return false;
            if (baseVertex != 0)
                for (u32 i = 0; i < n; ++i)
                    indices[base + i] += baseVertex;
        }
        else if (id == kChunkLmuv)
        {
            u32 n = 0;
            if (!in.readU32(n)) return false;
            std::vector<float> raw2((size_t)n * 2);
            if (!in.readF32Array(raw2.data(), n * 2)) return false;
            localLmuv.resize(n);
            for (u32 i = 0; i < n; ++i)
                localLmuv[i] = Vec2(raw2[(size_t)i * 2], raw2[(size_t)i * 2 + 1]);
        }
        else
        {
            // SKIN and anything newer: skip (static loading for now)
            in.setCursor(subEnd);
        }
        if (in.cursor() != subEnd) in.setCursor(subEnd);
    }

    // keep lmuvs aligned 1:1 with verts even for BUFFs with no LMUV chunk
    // (padded with zero UVs) — set_lightmap_uvs() needs one entry per vertex
    const u32 localVertCount = (u32)verts.size() - baseVertex;
    lmuvs.resize(verts.size());
    if (!localLmuv.empty() && (u32)localLmuv.size() == localVertCount)
    {
        for (u32 i = 0; i < localVertCount; ++i) lmuvs[baseVertex + i] = localLmuv[i];
        hasAnyLmuv = true;
    }

    mesh.add_surface(firstIndex, (u32)indices.size() - firstIndex, (int)materialIndex,
                     BoundingBox(mn, mx));
    return true;
}

bool MeshLoader::load(const char* path, Mesh& out, std::vector<MaterialDesc>* materials)
{
    scene::ByteArray data;
    if (!fs::getFilesystem().readFile(path, data))
    {
        gl::Log::Error("MeshLoader: cannot read '%s'", path);
        return false;
    }
    data.resetCursor();

    u32 magic = 0, version = 0;
    if (!data.readU32(magic) || !data.readU32(version) || magic != kMeshMagic)
    {
        gl::Log::Error("MeshLoader: '%s' is not a mesh file", path);
        return false;
    }

    std::vector<MeshVertex> verts;
    std::vector<u32> indices;
    std::vector<Vec2> lmuvs;
    bool hasAnyLmuv = false;
    std::vector<MaterialDesc> descs; // always captured, regardless of `materials`
    int buffers = 0;

    while (data.cursor() + 8 <= data.size())
    {
        u32 id = 0, length = 0;
        if (!data.readU32(id) || !data.readU32(length)) break;
        const u32 chunkEnd = data.cursor() + length;

        bool ok = true;
        if (id == kChunkMats)
            ok = parseMaterials(data, descs, version);
        else if (id == kChunkBuff)
        {
            ok = parseBuffer(data, chunkEnd, verts, indices, lmuvs, hasAnyLmuv, out);
            ++buffers;
        }
        else if (id == kChunkSkel)
        {
            // skeleton: skipped until skinned meshes land
        }

        if (!ok)
        {
            gl::Log::Error("MeshLoader: '%s' has a corrupt chunk (0x%08x)", path, id);
            return false;
        }
        data.setCursor(chunkEnd);
    }

    if (verts.empty() || indices.empty())
    {
        gl::Log::Error("MeshLoader: '%s' has no geometry", path);
        return false;
    }

    // set_data clears surfaces, so stash the ones parseBuffer registered
    std::vector<Surface> surfaces = out.surfaces();
    // Sort by material slot so the renderer naturally groups same-material
    // draws together — reduces texture binds with zero per-frame cost.
    std::sort(surfaces.begin(), surfaces.end(), [](const Surface& a, const Surface& b) {
        return a.material_slot < b.material_slot;
    });
    out.set_data(verts.data(), (u32)verts.size(), indices.data(), (u32)indices.size());
    for (const Surface& s : surfaces)
        out.add_surface(s.first_index, s.index_count, s.material_slot, s.bounds);
    out.compute_tangents();
    if (hasAnyLmuv && lmuvs.size() == verts.size())
        out.set_lightmap_uvs(lmuvs.data(), (u32)lmuvs.size());

    // Only build+texture Mesh's own owned materials when the caller ISN'T
    // about to build its own from `descs` (see buildMaterials's doc
    // comment: it's the convenience path for callers with no per-app
    // material loop). Every current `materials`-passing caller
    // (sponza/pbr_sponza/powerplant/fresnel/meshes demos) already discards
    // Mesh's owned materials and builds its own with its own texture-path
    // convention (e.g. sponza's "textures/" subfolder, which dirOf(path)
    // here doesn't know about) — running buildMaterials for them was pure
    // wasted texture-load attempts plus spurious "not found" warnings.
    if (!descs.empty() && !materials) buildMaterials(path, descs, out);
    if (materials) *materials = descs;

    gl::Log::Info("MeshLoader: '%s' — %d surfaces, %u verts, %u indices, %zu materials", path,
                  buffers, (u32)verts.size(), (u32)indices.size(), descs.size());
    return true;
}

namespace
{
void writeCString(scene::ByteArray& out, const std::string& s)
{
    out.writeBytes((const gl::u8*)s.c_str(), (gl::u32)s.size() + 1); // include the trailing NUL
}

// [id][length placeholder] now, returns the offset to patch once the
// chunk's payload has been written (see endChunk)
u32 beginChunk(scene::ByteArray& out, u32 id)
{
    out.writeU32(id);
    out.writeU32(0);
    return out.cursor();
}

void endChunk(scene::ByteArray& out, u32 payloadStart)
{
    u32 end = out.cursor();
    out.seek(payloadStart - 4);
    out.writeU32(end - payloadStart);
    out.seek(end);
}
} // namespace

bool MeshLoader::save(const char* path, const Mesh& mesh, const std::vector<Material*>& materials)
{
    const std::vector<MeshVertex>& verts = mesh.vertices();
    const std::vector<u32>& indices = mesh.indices();
    const std::vector<Surface>& surfaces = mesh.surfaces();
    if (verts.empty() || indices.empty() || surfaces.empty())
    {
        // happens if free_cpu() was called (GPU-only) or the mesh is empty —
        // either way there's no CPU data left to serialize
        gl::Log::Error("MeshLoader::save: '%s' has no CPU-side geometry to write", path);
        return false;
    }

    const std::vector<Vec2>& lmuvs = mesh.lightmap_uvs();
    const bool hasLmuv = mesh.has_lightmap_uvs() && lmuvs.size() == verts.size();

    scene::ByteArray out;
    out.setBigEndian(false);
    out.writeU32(kMeshMagic);
    out.writeU32(kMeshVersion3);

    // MATS
    {
        u32 start = beginChunk(out, kChunkMats);
        out.writeU32((u32)materials.size());
        for (size_t i = 0; i < materials.size(); ++i)
        {
            const Material* mat = materials[i];
            char name[32];
            std::snprintf(name, sizeof(name), "material%zu", i);
            writeCString(out, name);

            Vec3 diffuse = mat ? mat->base_color : Vec3(1.f, 1.f, 1.f);
            out.writeF32(diffuse.x);
            out.writeF32(diffuse.y);
            out.writeF32(diffuse.z);
            float specular = mat ? mat->specular : 0.f;
            out.writeF32(specular);
            out.writeF32(specular);
            out.writeF32(specular);
            out.writeF32(mat ? mat->shininess : 32.f);

            std::string diffuseTexName =
                (mat && mat->diffuse) ? assets::AssetManager::instance().nameForTexture(mat->diffuse) : std::string();
            out.writeU8(diffuseTexName.empty() ? 0 : 1);
            if (!diffuseTexName.empty()) writeCString(out, diffuseTexName);

            gl::u8 kind = 0;
            float extra0 = 0.f, extra1 = 0.f;
            std::string normalMapName;
            if (const ReflectiveMaterial* refl = mat ? mat->as<ReflectiveMaterial>() : nullptr)
            {
                kind = 1;
                extra0 = refl->reflectivity;
            }
            else if (const PBRMaterial* pbr = mat ? mat->as<PBRMaterial>() : nullptr)
            {
                kind = 2;
                extra0 = pbr->metallic;
                extra1 = pbr->roughness;
                if (pbr->normal_map) normalMapName = assets::AssetManager::instance().nameForTexture(pbr->normal_map);
            }
            out.writeU8(kind);
            out.writeF32(extra0);
            out.writeF32(extra1);
            writeCString(out, normalMapName);

            std::string lightmapTexName =
                (mat && mat->lightmap) ? assets::AssetManager::instance().nameForTexture(mat->lightmap) : std::string();
            writeCString(out, lightmapTexName);
        }
        endChunk(out, start);
    }

    // one BUFF per surface, in slot order. The reader appends each BUFF's
    // own VRTS onto one growing shared array and offsets its IDXS by the
    // vertex count seen so far (parseBuffer's baseVertex) — so unlike
    // Mesh's own single shared vertex/index buffer at runtime, each BUFF
    // chunk on disk needs its OWN self-contained, 0-based vertex subset:
    // remap this surface's referenced global vertex indices down to local
    // ones instead of writing the whole mesh into every chunk.
    for (const Surface& s : surfaces)
    {
        std::vector<MeshVertex> localVerts;
        std::vector<Vec2> localLmuv;
        std::vector<u32> localIndices;
        localIndices.reserve(s.index_count);
        std::unordered_map<u32, u32> globalToLocal;
        globalToLocal.reserve(s.index_count);

        for (u32 i = 0; i < s.index_count; ++i)
        {
            u32 g = indices[s.first_index + i];
            auto it = globalToLocal.find(g);
            u32 local;
            if (it == globalToLocal.end())
            {
                local = (u32)localVerts.size();
                globalToLocal.emplace(g, local);
                localVerts.push_back(verts[g]);
                if (hasLmuv) localLmuv.push_back(lmuvs[g]);
            }
            else
            {
                local = it->second;
            }
            localIndices.push_back(local);
        }

        u32 buffStart = beginChunk(out, kChunkBuff);
        out.writeU32((u32)s.material_slot);
        out.writeU32(0); // flags — no skinning support in the editor's own writer yet

        {
            u32 vrtsStart = beginChunk(out, kChunkVrts);
            out.writeU32((u32)localVerts.size());
            for (const MeshVertex& v : localVerts)
            {
                out.writeF32(v.position.x);
                out.writeF32(v.position.y);
                out.writeF32(v.position.z);
                out.writeF32(v.normal.x);
                out.writeF32(v.normal.y);
                out.writeF32(v.normal.z);
                out.writeF32(v.uv.x);
                out.writeF32(v.uv.y);
            }
            endChunk(out, vrtsStart);
        }
        {
            u32 idxsStart = beginChunk(out, kChunkIdxs);
            out.writeU32((u32)localIndices.size());
            for (u32 idx : localIndices)
                out.writeU32(idx);
            endChunk(out, idxsStart);
        }
        if (hasLmuv)
        {
            u32 lmuvStart = beginChunk(out, kChunkLmuv);
            out.writeU32((u32)localLmuv.size());
            for (const Vec2& uv : localLmuv)
            {
                out.writeF32(uv.x);
                out.writeF32(uv.y);
            }
            endChunk(out, lmuvStart);
        }

        endChunk(out, buffStart);
    }

    std::ofstream f(path, std::ios::binary);
    if (!f.is_open())
    {
        gl::Log::Error("MeshLoader::save: failed to open '%s' for writing", path);
        return false;
    }
    f.write((const char*)out.data(), out.size());
    if (!f)
    {
        gl::Log::Error("MeshLoader::save: failed writing '%s'", path);
        return false;
    }

    gl::Log::Info("MeshLoader::save: '%s' — %zu surfaces, %zu verts, %zu indices, %zu materials", path,
                  surfaces.size(), verts.size(), indices.size(), materials.size());
    return true;
}
