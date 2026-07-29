#include "scene/LightmapBaker.hpp"
#include "scene/Scene.hpp"
#include "scene/MeshInstance.hpp"
#include "scene/Mesh.hpp"
#include "scene/Material.hpp"
#include <algorithm>
#include <random>
#include <chrono>

namespace
{
struct BakeVertex
{
    Vec3 pos;
    Vec3 normal;
    Vec2 uv2;
};

void CollectTriangles(Node* node, std::vector<Triangle>& out)
{
    if (MeshInstance* mi = node->as<MeshInstance>())
    {
        Mesh* mesh = mi->get_mesh();
        if (mesh)
        {
            const Mat4& world = mi->get_world_matrix();
            const std::vector<MeshVertex>& verts = mesh->vertices();
            const std::vector<u32>& indices = mesh->indices();
            for (const Surface& s : mesh->surfaces())
            {
                for (u32 i = s.first_index; i + 2 < s.first_index + s.index_count; i += 3)
                {
                    Vec3 a = world * verts[indices[i]].position;
                    Vec3 b = world * verts[indices[i + 1]].position;
                    Vec3 c = world * verts[indices[i + 2]].position;
                    out.emplace_back(a, b, c);
                }
            }
        }
    }
    for (Node* child : node->get_children())
        CollectTriangles(child, out);
}

Vec3 SampleCosineHemisphere(const Vec3& n, std::mt19937& rng)
{
    std::uniform_real_distribution<float> dist(0.f, 1.f);
    float u1 = dist(rng), u2 = dist(rng);
    float r = sqrtf(u1);
    float theta = 6.28318530718f * u2;
    float x = r * cosf(theta);
    float y = r * sinf(theta);
    float z = sqrtf(std::max(0.f, 1.f - u1));

    Vec3 up = (fabsf(n.z) < 0.999f) ? Vec3(0.f, 0.f, 1.f) : Vec3(1.f, 0.f, 0.f);
    Vec3 tangent = Vec3::Cross(up, n).normalized();
    Vec3 bitangent = Vec3::Cross(n, tangent);
    return (tangent * x + bitangent * y + n * z).normalized();
}

float EdgeFunction(const Vec2& a, const Vec2& b, const Vec2& p)
{
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}
} // namespace

bool LightmapBakeJob::Begin(Scene& scene, MeshInstance* target, const Vec3& sunDir,
                            const Vec3& ambientColor, const LightmapBakeSettings& settings)
{
    m_built = false;
    m_cursor = 0;
    m_texels.clear();

    Mesh* mesh = target ? target->get_mesh() : nullptr;
    if (!mesh || !mesh->has_lightmap_uvs()) return false;

    m_settings = settings;
    m_ambientColor = ambientColor;
    m_toSun = (-sunDir).normalized();

    // occluder set: every MeshInstance in the scene, including `target`
    // itself (self-shadowing — one wall of the same mesh occluding another)
    std::vector<Triangle> occluders;
    CollectTriangles(&scene.root(), occluders);
    m_collision = CollisionSystem();
    m_collision.addTriangles(occluders);

    const int W = m_settings.resolution, H = m_settings.resolution;
    m_pixels.assign((size_t)W * H * 4, 0);
    m_covered.assign((size_t)W * H, false);

    const Mat4& world = target->get_world_matrix();
    const std::vector<MeshVertex>& verts = mesh->vertices();
    const std::vector<u32>& indices = mesh->indices();
    const std::vector<Vec2>& lmuvs = mesh->lightmap_uvs();

    // scale-relative push-off (see LightmapBakeSettings::bias's own doc
    // comment) — world-space diagonal, not local, since rays are cast in
    // world space
    Vec3 worldMin = world * mesh->bounds().min;
    Vec3 worldMax = world * mesh->bounds().max;
    float sceneDiagonal = (worldMax - worldMin).length();
    float bias = m_settings.bias * sceneDiagonal;

    // fast pass: rasterize every triangle's UV2 into texel space, building
    // the flat worklist. No ray casting here — that's Step()'s job, spread
    // over multiple frames.
    for (const Surface& s : mesh->surfaces())
    {
        for (u32 i = s.first_index; i + 2 < s.first_index + s.index_count; i += 3)
        {
            BakeVertex tri[3];
            for (int k = 0; k < 3; ++k)
            {
                u32 idx = indices[i + k];
                tri[k].pos = world * verts[idx].position;
                tri[k].normal = world.mult33Vec(verts[idx].normal).normalized();
                tri[k].uv2 = lmuvs[idx];
            }

            Vec2 p0(tri[0].uv2.x * W, tri[0].uv2.y * H);
            Vec2 p1(tri[1].uv2.x * W, tri[1].uv2.y * H);
            Vec2 p2(tri[2].uv2.x * W, tri[2].uv2.y * H);
            float area = EdgeFunction(p0, p1, p2);
            if (fabsf(area) < 1e-8f) continue;

            int minX = std::max(0, (int)floorf(std::min({p0.x, p1.x, p2.x})));
            int maxX = std::min(W - 1, (int)ceilf(std::max({p0.x, p1.x, p2.x})));
            int minY = std::max(0, (int)floorf(std::min({p0.y, p1.y, p2.y})));
            int maxY = std::min(H - 1, (int)ceilf(std::max({p0.y, p1.y, p2.y})));

            for (int py = minY; py <= maxY; ++py)
            {
                for (int px = minX; px <= maxX; ++px)
                {
                    Vec2 p((float)px + 0.5f, (float)py + 0.5f);
                    float w0 = EdgeFunction(p1, p2, p) / area;
                    float w1 = EdgeFunction(p2, p0, p) / area;
                    float w2 = EdgeFunction(p0, p1, p) / area;
                    const float eps = -1e-4f;
                    if (w0 < eps || w1 < eps || w2 < eps) continue;

                    Vec3 worldPos = tri[0].pos * w0 + tri[1].pos * w1 + tri[2].pos * w2;
                    Vec3 worldNormal =
                        (tri[0].normal * w0 + tri[1].normal * w1 + tri[2].normal * w2).normalized();

                    LightmapTexelJob job;
                    job.world_pos = worldPos + worldNormal * bias;
                    job.world_normal = worldNormal;
                    job.pixel_index = py * W + px;
                    m_texels.push_back(job);
                    m_covered[(size_t)job.pixel_index] = true;
                }
            }
        }
    }

    m_built = true;
    return true;
}

bool LightmapBakeJob::Step(float budgetMs)
{
    if (!m_built) return false;

    std::mt19937 rng((unsigned)(0xA57ADE + m_cursor));
    auto t0 = std::chrono::steady_clock::now();
    const size_t kTimeCheckInterval = 16; // avoid a clock() call per texel

    while (m_cursor < m_texels.size())
    {
        const LightmapTexelJob& job = m_texels[m_cursor];

        int unoccluded = 0;
        for (int s = 0; s < m_settings.ao_samples; ++s)
        {
            Vec3 dir = SampleCosineHemisphere(job.world_normal, rng);
            CollisionInfo info;
            Ray ray(job.world_pos, dir);
            if (!m_collision.rayCast(ray, m_settings.max_distance, info)) ++unoccluded;
        }
        float ao = m_settings.ao_samples > 0 ? (float)unoccluded / (float)m_settings.ao_samples : 1.f;
        ao = std::max(ao, m_settings.ao_floor);

        CollisionInfo sunInfo;
        Ray sunRay(job.world_pos, m_toSun);
        bool sunOccluded = m_collision.rayCast(sunRay, m_settings.max_distance, sunInfo);

        size_t pi = (size_t)job.pixel_index * 4;
        m_pixels[pi + 0] = (gl::u8)std::min(255.f, m_ambientColor.x * ao * 255.f);
        m_pixels[pi + 1] = (gl::u8)std::min(255.f, m_ambientColor.y * ao * 255.f);
        m_pixels[pi + 2] = (gl::u8)std::min(255.f, m_ambientColor.z * ao * 255.f);
        m_pixels[pi + 3] = sunOccluded ? 0 : 255;

        ++m_cursor;
        if (m_cursor % kTimeCheckInterval == 0)
        {
            float elapsed = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (elapsed >= budgetMs) break;
        }
    }

    return m_cursor < m_texels.size();
}

float LightmapBakeJob::progress() const
{
    if (m_texels.empty()) return m_built ? 1.f : 0.f;
    return (float)m_cursor / (float)m_texels.size();
}

const std::vector<gl::u8>& LightmapBakeJob::Finish()
{
    // 3x3 box blur, covered texels only (never blends in the black
    // uncovered background) — a cheap stand-in for real denoising, needed
    // because ao_samples per texel is still low enough to look grainy on
    // its own
    const int W = m_settings.resolution, H = m_settings.resolution;
    std::vector<gl::u8> blurred = m_pixels;
    for (int py = 0; py < H; ++py)
    {
        for (int px = 0; px < W; ++px)
        {
            if (!m_covered[(size_t)py * W + px]) continue;
            int sum[4] = {0, 0, 0, 0};
            int n = 0;
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = px + dx, ny = py + dy;
                    if (nx < 0 || nx >= W || ny < 0 || ny >= H) continue;
                    if (!m_covered[(size_t)ny * W + nx]) continue;
                    size_t npi = ((size_t)ny * W + nx) * 4;
                    sum[0] += m_pixels[npi + 0];
                    sum[1] += m_pixels[npi + 1];
                    sum[2] += m_pixels[npi + 2];
                    sum[3] += m_pixels[npi + 3];
                    ++n;
                }
            }
            size_t pi = ((size_t)py * W + px) * 4;
            blurred[pi + 0] = (gl::u8)(sum[0] / n);
            blurred[pi + 1] = (gl::u8)(sum[1] / n);
            blurred[pi + 2] = (gl::u8)(sum[2] / n);
            blurred[pi + 3] = (gl::u8)(sum[3] / n);
        }
    }
    m_pixels = std::move(blurred);
    return m_pixels;
}
