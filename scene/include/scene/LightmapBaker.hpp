#pragma once

#include "scene/Math.hpp"
#include "scene/Collision.hpp"
#include <coregl/gl_types.hpp>
#include <vector>

class Scene;
class MeshInstance;

struct LightmapBakeSettings
{
    int resolution = 256;    // texel width/height of the output texture
    int ao_samples = 32;     // cosine-weighted hemisphere rays per texel
    // Push along the normal before any ray, as a FRACTION of the mesh's own
    // bounding-box diagonal (not an absolute world distance) — a fixed
    // absolute constant looks fine at one scale and causes self-
    // intersection acne (a ray immediately re-hitting the surface it left)
    // at another, same class of bug as SceneRenderer's own
    // set_shadow_normal_bias() gotcha. 0.001 = 0.1% of the mesh's diagonal.
    float bias = 0.001f;
    float max_distance = 1000.f;
    // Floor under the AO term (0..1) — this bake is single-bounce (pure
    // hemisphere visibility, no indirect bounce contribution at all), so a
    // fully enclosed corner naturally computes AO near 0; multiplied by a
    // dim ambient_color that reads as flat black on screen, with nothing
    // filling it back in the way a real bounce would. This floor is a
    // cheap stand-in for that missing bounce term, not physically correct.
    float ao_floor = 0.15f;
};

// One covered lightmap texel, precomputed by LightmapBakeJob::Begin() —
// the expensive part (ray casting) happens later, incrementally, in Step().
struct LightmapTexelJob
{
    Vec3 world_pos;
    Vec3 world_normal;
    int pixel_index; // into the W*H pixel buffer
};

// Resumable lightmap bake for `target` (a MeshInstance whose mesh already
// has a lightmap UV2 layout — see Mesh::has_lightmap_uvs(), populated by
// the Blender exporter's LMUV chunk):
//   RGB = ambientColor * hemisphere-sampled ambient occlusion (baked GI)
//   A   = sun visibility (1 = unoccluded, 0 = fully shadowed) — kLmFS
//         multiplies its real-time direct-sun term by this, since that
//         term otherwise has no shadow test at all (see SceneShaders.hpp's
//         kLmFS doc comment).
//
// Deliberately NOT a one-shot call + NOT threaded: Begin() does the cheap
// setup (build the occluder triangle soup, rasterize the mesh's own UV2
// into a flat worklist of covered texels — no ray casting yet), then the
// caller drives Step(texelsPerCall) once per editor frame, budgeting how
// much ray-casting work happens before control returns to the render loop
// — keeps the UI responsive with zero threads/locks/races against the
// scene being edited mid-bake (this codebase has never used std::thread
// anywhere; a background thread would be its first, with real risk of
// touching Scene/GL state the main thread also touches — this avoids that
// entirely instead of trying to synchronize it).
class LightmapBakeJob
{
public:
    // Validates target, builds the occluder soup + texel worklist. Returns
    // false (nothing else usable) if target's mesh has no lightmap UVs.
    bool Begin(Scene& scene, MeshInstance* target, const Vec3& sunDir, const Vec3& ambientColor,
              const LightmapBakeSettings& settings);

    // Ray-casts texels from the worklist until `budgetMs` milliseconds have
    // elapsed (checked periodically, not per-texel — a texel's own cost
    // scales with ao_samples * occluder triangle count, so a texel COUNT
    // budget would over/under-shoot the frame badly across different scene
    // sizes; a time budget self-adjusts). Returns true if there's still
    // work left (call again next frame), false once done.
    bool Step(float budgetMs);

    float progress() const; // 0..1

    // Only valid after Step() has returned false. Applies the final
    // coverage-aware blur pass and returns the finished RGBA8 buffer
    // (resolution*resolution*4 bytes).
    const std::vector<gl::u8>& Finish();

private:
    LightmapBakeSettings m_settings;
    Vec3 m_ambientColor;
    Vec3 m_toSun;
    CollisionSystem m_collision; // occluder triangle soup, built once in Begin()
    std::vector<LightmapTexelJob> m_texels;
    std::vector<gl::u8> m_pixels;
    std::vector<bool> m_covered;
    size_t m_cursor = 0;
    bool m_built = false;
};
