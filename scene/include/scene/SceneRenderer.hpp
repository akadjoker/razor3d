#pragma once

#include "scene/Math.hpp"
#include "scene/Scene.hpp"
#include "scene/SceneOctree.hpp"
#include "scene/ViewportFit.hpp"
#include <coregl/gl_batch.hpp>
#include <coregl/gl_framebuffer.hpp>
#include <coregl/gl_shader.hpp>
#include <coregl/gl_texture.hpp>
#include <vector>

namespace gl
{
class FrameBuffer;
}
class Camera3D;
class WaterNode;
class MirrorNode;
class LightNode;
class ParticleSystemNode;
class DecalSystemNode;
class GrassSystemNode;
class TreeSystemNode;
class RibbonTrailNode;
class BillboardNode;
class TerrainPagingNode;
class SkinnedMeshInstance;
class MeshInstance;

// Draws a Scene. This is the engine-side boundary: game code builds the node
// tree and calls render() — it never touches coregl directly.
//
// The pipeline is fixed; the number of VIEWS is not. A RenderView is one
// rendering of the scene from one point of view into one target. The main
// view (active camera → screen) always runs; special nodes add extra views
// before it: each WaterNode adds a mirrored reflection view and a clipped
// refraction view into its own textures, which the water surface then
// samples in the main pass. Shadow cascades and mirrors join the same loop
// later — all invisible to the caller.
class SceneRenderer
{
public:
    SceneRenderer() = default;
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    bool init();    // compiles the built-in shaders; needs a live GL context
    void release(); // frees GL objects (call before the context dies)

    void set_clear_color(float r, float g, float b);
    void set_light_dir(const Vec3& dir); // direction the light travels
    // fill light added on top of the sun term everywhere (forward + terrain
    // shaders), so surfaces facing away from the sun read as dim ambient
    // instead of pure black. Default matches the old hardcoded floor.
    void set_ambient_color(const Vec3& c) { m_ambientColor = c; }

    // ── sky : three kinds, all drawn in every view so water
    // reflections show them too). Lighting is independent: set_light_dir
    // keeps driving sun light/shadows/fog whatever the background is.
    // procedural: gradient + sun disc derived from the light direction —
    // animate set_light_dir and dawn/day/dusk/night follow
    void set_sky_enabled(bool on)
    {
        m_sky_enabled = on;
        if (on) m_skybox = nullptr, m_skydome = nullptr;
    }
    // skybox: 6-face cubemap sampled by view direction (null disables)
    void set_skybox(gl::Texture* cubemap)
    {
        m_skybox = cubemap;
        if (cubemap) m_sky_enabled = false, m_skydome = nullptr;
    }
    // skydome: equirectangular panorama texture (null disables)
    void set_skydome(gl::Texture* panorama)
    {
        m_skydome = panorama;
        if (panorama) m_sky_enabled = false, m_skybox = nullptr;
    }

    // ── post-processing ──
    // The main view renders into an HDR target; a filmic tonemap brings it
    // to the screen (strong lights roll off instead of clipping). With
    // godrays on (needs enable_shadows), a volumetric pass marches the last
    // shadow cascade and adds the sun's in-scattered light before the
    // tonemap. With ssao on, a hemisphere-kernel ambient occlusion pass
    // darkens contact creases (corners, where objects meet the floor) before
    // godrays — normals are reconstructed from the depth buffer, no G-buffer
    // needed. With bloom on, pixels brighter than the threshold are
    // extracted, blurred (separable: one horizontal pass then one vertical
    // pass, at half resolution — cheap, and a single 9-tap gaussian each way
    // already looks soft since it runs twice) and added back on top, after
    // godrays so the sun's in-scattered light blooms too. Call after init().
    bool enable_post(bool godrays = true, bool ssao = true, bool bloom = true);
    void set_exposure(float e) { m_exposure = e; }
    // debug: toggle SSAO at runtime without reallocating its targets
    void set_ssao_enabled(bool on) { m_ssao_enabled = on; }
    // radius: sample radius in view-space units (bigger = softer/wider AO).
    // strength: pow() exponent on the occlusion factor (bigger = darker).
    void set_ssao_params(float radius, float strength)
    {
        m_ssaoRadius = radius;
        m_ssaoStrength = strength;
    }
    // debug: toggle bloom at runtime without reallocating its targets
    void set_bloom_enabled(bool on) { m_bloom_enabled = on; }
    // threshold: HDR brightness (post-exposure... no, pre-exposure, same
    // units as the scene's own HDR values) above which a pixel starts
    // contributing to the glow. intensity: how much of the blurred result
    // gets added back on top of the sharp image.
    void set_bloom_params(float threshold, float intensity)
    {
        m_bloomThreshold = threshold;
        m_bloomIntensity = intensity;
    }

    // ── directional-light shadows (CSM) ──
    // Call once after init(). Splits the camera frustum into `cascades`
    // slices, each with its own depth map layer fitted tightly around it
    // (texel-snapped). `distance` caps how far shadows reach — smaller
    // means sharper shadows for the same resolution.
    bool enable_shadows(int cascades = 4, int resolution = 2048, float distance = 200.f);
    // world-space normal-offset push used to dodge shadow acne before
    // sampling the CSM (see u_shadowNormalBias in SceneShaders.hpp) — the
    // default (0.05) assumes vehicle/building-scale objects (tens of world
    // units); a human-scale scene (a character ~1 world unit tall) needs a
    // proportionally smaller value or the fixed push reads as detached/
    // "peter-panning" shadows at floor and wall contacts.
    void set_shadow_normal_bias(float b) { m_shadowNormalBias = b; }
    // glPolygonOffset used during the CSM depth pass. Larger values fight
    // shadow acne on sloped surfaces but can pull the occluder depth far
    // enough from the light to create light leaks at wall/floor contacts.
    // Scenes with small world units (human-scale) usually need smaller
    // values than the engine default (2.5, 4).
    void set_shadow_polygon_offset(float factor, float units)
    {
        m_shadowPolygonOffsetFactor = factor;
        m_shadowPolygonOffsetUnits = units;
    }
    // debug (see u_debugShadowClip in SceneShaders.hpp): 0 off, 1 tints a
    // fragment magenta wherever its shadow-space projection falls outside
    // the active cascade's own light-space box (bias/offset tuning can't
    // fix that — the point isn't tested against the shadow map at all
    // there), 2 shows the raw computed occlusion value as grayscale
    // everywhere, bypassing lighting entirely (is the shadow test itself
    // wrong at a suspect line, or is the line introduced later?).
    void set_debug_shadow_clip(int mode) { m_debugShadowClip = mode; }
    // cull mode used while rasterizing casters into the shadow depth map.
    // Default NONE (both faces write depth) so single-sided open geometry
    // (fences, thin walls with no back face) still casts a shadow at all;
    // FRONT/BACK are useful for A/B testing whether a light-leak artifact
    // is tied to which face of a caster gets rasterized.
    void set_shadow_cull_mode(gl::CullMode mode) { m_shadowCullMode = mode; }
    // debug: draws the raw shadow-map depth (cascade layer 0) as a
    // grayscale thumbnail in the top-left corner — what actually got
    // rasterized into the depth map, directly, instead of inferring it
    // from receiver-side shading (black = near the light, white = far/no
    // caster there — a caster's silhouette should read as a crisp dark
    // shape with a clean edge; a fuzzy/missing edge there is a rasterization
    // problem, not a bias one).
    void set_show_shadow_map(bool on) { m_show_shadow_map = on; }
    void set_show_cascades(bool on) { m_show_cascades = on; } // debug tint
    // debug: fully disable/re-enable shadow sampling in the forward shader
    // without tearing down the shadow map (toggle at runtime, no realloc)
    void set_shadows_active(bool on) { m_shadows_active = on; }
    // debug: wireframe sphere at every LightNode (radius = range for point/
    // spot; a fixed small radius for directional-only scenes with none) so
    // you can see where a light actually sits instead of guessing from the
    // lit result. Drawn last, on top, in every view.
    void set_show_light_gizmos(bool on) { m_show_light_gizmos = on; }
    // debug: wireframe box per SceneOctree node (leaf + internal) that
    // currently holds at least one instance — visualize the culling split
    void set_show_octree_debug(bool on) { m_show_octree_debug = on; }
    // debug: wireframe box per MeshInstance, its own world-transformed
    // Mesh::bounds() — "is this thing actually where/how big I think it
    // is" without guessing from the lit result (an empty/degenerate bounds
    // is a common reason a mesh silently never draws — the box would show
    // up as a single point or nothing at all, an immediate tell).
    void set_show_mesh_bounds(bool on) { m_show_mesh_bounds = on; }
    // debug: wireframe box around ONE surface of `inst`'s mesh —
    // surfaceIndex is the same index Mesh::dump_surfaces() prints, so
    // "which one is the floor" is: read the index off dump_surfaces()'s
    // bounds, pass it here, see the box land on the floor. No material/
    // shader touched, just line geometry drawn each frame; surfaceIndex < 0
    // disables.
    void set_debug_surface_index(MeshInstance* inst, int surfaceIndex)
    {
        m_debugSurfaceInst = inst;
        m_debugSurfaceIndex = surfaceIndex;
    }
    // debug: glPolygonMode(GL_LINE) over the main opaque pass — draws the
    // real triangle edges of whatever's bound, no extra geometry needed.
    // Desktop GL only (see gl::Renderer::SetWireframe).
    void set_wireframe(bool on) { m_wireframe = on; }

    // one full frame: extra views (water reflection/refraction), then the
    // main view from the scene's active camera. viewport_w/h set the camera
    // aspect and the GL viewport.
    void render(Scene& scene, int viewport_w, int viewport_h);

    // like render(), but the camera renders at a fixed virtual resolution
    // (virtualW/virtualH — this is what drives the camera aspect, exactly
    // like viewport_w/h above) regardless of the actual window size
    // (windowW/windowH), fit into it per `mode` (see scene/ViewportFit.hpp):
    // Stretch fills the window and distorts, Letterbox fits inside it with
    // black bars, Crop covers it with the overflow clipped. Composition
    // stays identical across window sizes/aspects — only how much of the
    // window shows it (and how much is bars) changes.
    void render_fit(Scene& scene, int windowW, int windowH, int virtualW, int virtualH,
                    ViewportFitMode mode = ViewportFitMode::Letterbox);

    // draws the extra views (water reflection/refraction) as corner overlays
    // — visual proof of what each pass produced
    void set_debug_views(bool on) { m_debug_views = on; }

    int last_item_count() const { return m_last_items; }
    // wall time of the main view's scene.collect() call alone (ms), isolated
    // from GL draw submission — for A/B'ing the spatial index's real CPU cost
    double last_collect_ms() const { return m_lastCollectMs; }

    // Builds (or rebuilds) the object-level spatial index used to accelerate
    // culling in every collect() call this renderer makes (main view + all
    // shadow passes). Static geometry only — call again after adding/moving/
    // removing MeshInstances. Call after the scene is fully populated.
    void build_spatial_index(Scene& scene);
    bool has_spatial_index() const { return m_octree_built; }
    // A/B toggle: use the built index (if any) or fall back to the plain
    // Node-tree walk, without rebuilding — for perf comparisons.
    void set_use_spatial_index(bool on) { m_octree_enabled = on; }
    bool use_spatial_index() const { return m_octree_enabled; }

    // snapshot of the core RenderStats taken at the end of render() — the
    // whole frame's draw calls/tris/binds/state changes, readable by game
    // code without touching gl:: directly
    const gl::RenderStats& frame_stats() const { return m_frameStats; }

    // on-screen stats panel (Batch + embedded font), drawn at the very end
    // of render(). Toggle from the game (F9 in the demos).
    void set_show_stats(bool on) { m_show_stats = on; }
    bool show_stats() const { return m_show_stats; }

    // Immediate-mode wireframe sphere in world space — call after render()
    // each frame you want it visible (nothing persists). Reuses the same
    // lazily-initialized gizmo batch as the light/octree debug draws; no
    // extra setup needed. Meant for live previews (a raycast pick point,
    // the radius a dig/brush would carve, an AI's sense radius, ...) where
    // spinning up a real Mesh/MeshInstance would be overkill.
    void draw_wire_sphere(Camera3D& camera, const Vec3& center, float radius, gl::u8 r = 255, gl::u8 g = 220,
                          gl::u8 b = 60, gl::u8 a = 255);

    // Same idea, a wireframe box (half-extent, not full size — matches
    // BoundingBox's own convention). Used for generic/brush-entity gizmos
    // (see BspInstance::entities()/entity_model_bounds) where a sphere
    // doesn't fit the shape.
    void draw_wire_box(Camera3D& camera, const Vec3& center, const Vec3& halfExtent, gl::u8 r = 60,
                       gl::u8 g = 220, gl::u8 b = 255, gl::u8 a = 255);
    // Same, for callers with no Camera3D node (e.g. an editor viewport's own fly camera).
    void draw_wire_box(const Mat4& viewProj, const Vec3& center, const Vec3& halfExtent, gl::u8 r = 60,
                       gl::u8 g = 220, gl::u8 b = 255, gl::u8 a = 255);

    // A wireframe rectangle outline in an arbitrary orientation (axisA/
    // axisB need not be world-aligned) — for planar node markers whose
    // extent is a size, not a mesh AABB (WaterNode/OceanNode/MirrorNode
    // selection highlight in ViewportPanel; draw_wire_box can't represent
    // MirrorNode's arbitrary rotation).
    void draw_wire_quad(const Mat4& viewProj, const Vec3& center, const Vec3& axisA, const Vec3& axisB,
                        float halfA, float halfB, gl::u8 r = 60, gl::u8 g = 220, gl::u8 b = 255,
                        gl::u8 a = 255);

    // A WayPointNode's points (already in world space — caller applies the
    // node's world matrix), connected by a polyline (back to point 0 too if
    // `closed`) plus a small wire sphere per point. `highlightIndex` (-1 =
    // none) draws that one point in `hr/hg/hb` instead of the base color,
    // for the Inspector's point list / viewport click selection.
    void draw_waypoint_path(const Mat4& viewProj, const std::vector<Vec3>& worldPoints, bool closed,
                            int highlightIndex, gl::u8 r = 255, gl::u8 g = 200, gl::u8 b = 40,
                            gl::u8 hr = 255, gl::u8 hg = 60, gl::u8 hb = 60);

    // A "3D label": projects `worldPos` through the camera and draws 2D
    // text there with the same embedded-font batch draw_stats() uses (no
    // separate font system — this is screen-space text pinned to a world
    // point, not real geometry). Skips drawing if the point is behind the
    // camera. `viewport_w`/`viewport_h` must match what render() was just
    // called with. Call after render(), like draw_wire_sphere/draw_wire_box.
    void draw_world_text(Camera3D& camera, const Vec3& worldPos, const char* text, int viewport_w,
                         int viewport_h, float size = 14.f, gl::u8 r = 255, gl::u8 g = 255,
                         gl::u8 b = 255, gl::u8 a = 255);

    // Ground reference grid on the XZ plane, centered at the origin —
    // editor-only affordance (size = full width/depth, step = cell size).
    void draw_grid(const Mat4& viewProj, float size = 40.f, float step = 1.f, gl::u8 r = 170, gl::u8 g = 170,
                   gl::u8 b = 170, gl::u8 a = 200);

    // Wireframe of a perspective camera's view volume — camWorld positions/
    // orients it (the frustum is built in camera-local space, -Z forward,
    // then transformed), fovDeg/aspect/nearD/farD match Camera3D's own lens.
    void draw_camera_frustum(const Mat4& viewProj, const Mat4& camWorld, float fovDeg, float aspect,
                             float nearD, float farD, gl::u8 r = 255, gl::u8 g = 255, gl::u8 b = 255,
                             gl::u8 a = 255);

private:
    void draw_stats(int viewport_w, int viewport_h);
    void draw_octree_debug(const Mat4& viewProj);
    static void collect_octree_bounds(const SceneOctreeNode* node, std::vector<const SceneOctreeNode*>& out);
    void draw_mesh_bounds_debug(Node& root, const Mat4& viewProj);
    void draw_debug_surface_index(const Mat4& viewProj);
    static void collect_mesh_instances(Node* node, std::vector<MeshInstance*>& out);

public:
    // One rendering of the scene into one target — render()/render_fit()
    // build one of these internally for the camera-driven main view (see
    // their own implementation), but the type and draw_view() itself are
    // public so a caller with its own camera/target (the razor3d editor's
    // ViewportPanel, e.g.) can drive an arbitrary render-to-texture view
    // directly, without needing a Scene::get_active_camera() or a trip
    // through the screen framebuffer the way render() always takes.
    struct RenderView
    {
        Mat4 view;
        Mat4 proj;
        gl::FrameBuffer* target = nullptr; // null = screen
        int w = 0, h = 0;
        // world plane; fragments with dot(p,plane) < 0 are clipped. The
        // default (0,0,0,1) means "keep everything" — required by the ES
        // in-shader clip path, which has no separate enable switch.
        Vec4 clip_plane = Vec4(0.f, 0.f, 0.f, 1.f);
        bool use_clip = false;
        bool mirrored = false; // planar reflection: flips front-face winding
        Vec3 cam_pos;          // eye position for this view (specular)
    };

    void draw_view(Scene& scene, const RenderView& v);

    // Same as draw_view(), but also runs the SSAO/Godrays/Bloom/Tonemap
    // chain (whichever of those enable_post()/set_*_enabled turned on) —
    // the "full render() quality" version of draw_view() for a caller with
    // its own camera. render()'s screen path composites this chain onto
    // the screen; this composites onto v.target instead (still "screen" if
    // v.target is null). Doesn't include render()'s OTHER extra draws
    // (water/mirror reflections, grass, trees, particles, lens flares) —
    // main pass + post only. Falls back to a plain draw_view() call if
    // post-processing isn't enabled or its targets fail to (re)allocate.
    void draw_view_post(Scene& scene, const RenderView& v);

    // render()'s screen path calls these itself from the scene's active
    // camera; draw_view() callers (a custom camera, not in the scene tree —
    // see ViewportPanel) get nothing for free and have to call this first
    // each frame, or draw_view() just samples whatever shadow map was left
    // over from the last time SOMETHING called it.
    void draw_shadow_views(Scene& scene, Camera3D* camera);

    // Same idea as draw_shadow_views() above, for local point/spot lights:
    // render()'s screen path collects them itself before its main draw_view
    // call; a draw_view() caller outside that path (ViewportPanel/GamePanel)
    // has to call this first each frame, or set_light_uniforms() (called
    // from inside draw_view) uploads whatever was collected last — nothing,
    // if render() never ran — and every local light is silently a no-op.
    // shadows=true also (re)builds each light's own shadow map
    // (draw_light_shadows) — skip it if you don't need local-light shadows
    // for this view, it's the more expensive half of this call.
    void update_lights(Scene& scene, bool shadows = true);

    // Same "render()-only" gotcha, for SkinnedMeshInstance: both
    // draw_shadow_views() above AND draw_view() itself read m_skinnedMeshes
    // (for shadow casting and the main skinned draw pass respectively),
    // but only render()'s own screen path ever populated it before this —
    // a draw_view()/draw_shadow_views() caller outside render() got an
    // empty list forever, so every skinned character was silently invisible
    // in the editor (both its shadow AND its own mesh). Call once per view,
    // before draw_shadow_views() (same position as update_lights() above).
    void update_skinned_meshes(Scene& scene);

    // Per-LightNode marker (from the last update_lights() call), drawn
    // after draw_view() like draw_wire_box: a point light gets 3 range
    // circles (XY/XZ/YZ, Unity-style — cheaper and clearer than a full
    // wireframe sphere) plus a small screen-facing cross at its position
    // (camRight/camUp orient it — pass the same basis the caller's own
    // camera uses); a spot light gets a cone instead of the circles.
    void draw_light_gizmos(const Mat4& viewProj, const Vec3& camRight, const Vec3& camUp);

    // Blender-style 3D cursor marker: a billboarded circle with alternating
    // red/white dashes plus a small crosshair, always drawn on top (no
    // depth test) so it stays visible regardless of what's behind it.
    // hoverAlpha (0..1, caller computes from screen-space mouse distance)
    // fades in a larger, translucent filled disc behind it as feedback that
    // the cursor is what's under the mouse right now — 0 draws no disc.
    void draw_cursor3d(const Mat4& viewProj, const Vec3& pos, const Vec3& camRight, const Vec3& camUp,
                       float radius = 0.2f, float hoverAlpha = 0.f);

    // Populates the lens-flare list and draws it against `cam` — one call
    // for both steps, same "v1 convenience" shape as update_lights(). Only
    // render()'s own screen path did this before now; draw_view()/
    // draw_view_post() callers (editor panels) got nothing without an
    // explicit call to this. Safe to call every frame even with zero
    // LensFlareNodes in the scene (no-ops).
    void update_lensflares(Scene& scene, Camera3D& cam);

    // render()'s screen path captures each WaterNode's reflection+
    // refraction views and each MirrorNode's reflection view (plus each
    // reflective Material's own env cubemap) itself, before its main
    // draw_view() call. A draw_view()/draw_view_post() caller outside that
    // path gets nothing for free — same "call it first or it's a silent
    // no-op" shape as draw_shadow_views()/update_lights() above. Must run
    // BEFORE the caller's own draw_view()/draw_view_post() call for this
    // view (it renders extra views of its own, so it can't run after
    // without clobbering whatever FBO is currently bound for the main view).
    void capture_water_and_mirrors(Scene& scene, const Mat4& view, const Mat4& proj,
                                   const Vec3& cameraPos, Camera3D& camera, int viewport_w, int viewport_h);

    // Grass/trees/water/mirror surfaces/particles/decals/ribbon trails/
    // billboards — render()'s screen path draws all of these itself right
    // after its main draw_view() call, landing in whatever target that
    // used. A draw_view()/draw_view_post() caller gets nothing for free
    // without this, same shape as update_lensflares() above. Call once per
    // view, right after draw_view()/draw_view_post() for that view — and
    // only after capture_water_and_mirrors() already ran this frame, or any
    // water/mirror surfaces sample stale/empty reflection textures.
    void draw_scene_effects(Scene& scene, const Mat4& view, const Mat4& proj, const Vec3& cameraPos,
                            Camera3D& camera);

    // TerrainLodNode/InfiniteTerrainNode/TerrainPagingNode each need the
    // current camera fed to them explicitly every frame (before
    // Scene::update()) to drive their own LOD/streaming — unlike
    // everything else in this file, render()'s own screen path doesn't do
    // this either (every demo that uses one of these calls
    // set_camera_position()/set_camera_forward()/set_lod_camera() itself,
    // see demos/terrain_lod, terrain_infinite, terrain_paging), so this
    // isn't wrapping an existing render()-only behavior for THAT part —
    // it's purely a convenience so ViewportPanel/GamePanel don't each
    // duplicate the same scene walk.
    //
    // It ALSO repopulates m_pagedTerrains (normally only done inside
    // render()'s own screen path, right before its draw_view() call) —
    // draw_view() itself already calls draw_paged_terrain() for any
    // splat-mode TerrainPagingNode found there (see draw_paged_terrain()'s
    // call site), but a draw_view()/draw_view_post() caller outside
    // render() never repopulates the list it reads from, so splat terrain
    // was silently invisible in the editor same as every other secondary
    // effect before its own wrapper existed. Must run BEFORE the caller's
    // draw_view()/draw_view_post() for this view, same timing requirement
    // as capture_water_and_mirrors() — draw_scene_effects() runs AFTER and
    // is too late for this one.
    void update_terrain_cameras(Scene& scene, const Vec3& camPos, const Vec3& camFwd, float fovyDeg,
                                int viewportH);

private:
    // Reads m_hdrColor (the main pass must already have rendered into
    // m_hdrFbo — draw_view_post() and render() both do this before calling
    // in), runs whichever of SSAO/Godrays/Bloom are enabled, tonemaps the
    // result into finalTarget (null = screen, using m_outputX/Y/W/H's
    // render_fit() rect if set — same as render()'s own screen path used
    // to inline).
    void run_post_chain(int viewport_w, int viewport_h, const Mat4& view, const Mat4& proj,
                        const Vec3& cameraPos, gl::FrameBuffer* finalTarget);

    void draw_ocean_surface(class OceanNode* ocean, const Mat4& view, const Mat4& proj,
                            const Vec3& cameraPos);
    void draw_light_shadows(Scene& scene); // point cubemaps + spot maps
    void set_light_uniforms();
    static void collect_lights(Node* node, std::vector<LightNode*>& out);
    void draw_water_surfaces(const Mat4& view, const Mat4& proj, const Vec3& cameraPos,
                             float camNear, float camFar);
    void draw_mirror_surfaces(const Mat4& view, const Mat4& proj, const Vec3& cameraPos);
    void draw_debug_views(int viewport_w, int viewport_h);
    void draw_shadow_map_debug(int viewport_w, int viewport_h);
    static void collect_water(Node* node, std::vector<WaterNode*>& out);
    static void collect_mirrors(Node* node, std::vector<MirrorNode*>& out);
    // captures each reflective Material's own environment cubemap once per
    // frame (see draw_view's opaque loop for where it's sampled) — driven
    // by which MATERIALS are in use this frame, not a dedicated node type:
    // any existing MeshInstance becomes reflective just by having one of
    // these materials assigned.
    void capture_reflective_materials(Scene& scene, const Mat4& proj);
    void draw_particles(const Mat4& viewProj);
    static void collect_particles(Node* node, std::vector<ParticleSystemNode*>& out);
    static void collect_decals(Node* node, std::vector<DecalSystemNode*>& out);
    void draw_grass(const Mat4& viewProj);
    static void collect_grass(Node* node, std::vector<GrassSystemNode*>& out);
    void draw_trees(const Mat4& viewProj);
    static void collect_trees(Node* node, std::vector<TreeSystemNode*>& out);
    void draw_ribbontrails(const Mat4& viewProj);
    static void collect_ribbontrails(Node* node, std::vector<RibbonTrailNode*>& out);
    void draw_billboards(const Mat4& viewProj);
    static void collect_billboards(Node* node, std::vector<BillboardNode*>& out);
    // splat-mode paged terrain, drawn inside every view (reflections too)
    void draw_paged_terrain(const RenderView& v, const Frustum& frustum);
    // GPU-skinned characters (kSkinnedVS + the forward FS)
    void draw_skinned(const RenderView& v, const Frustum& frustum);
    static void collect_skinned(Node* node, std::vector<SkinnedMeshInstance*>& out);
    static void collect_paged_terrain(Node* node, std::vector<TerrainPagingNode*>& out);
    void draw_lensflares(Camera3D& cam);
    static void collect_lensflares(Node* node, std::vector<class LensFlareNode*>& out);

    // forward pass
    gl::Shader m_forward;
    gl::i32 m_locModel = -1;
    gl::i32 m_locViewProj = -1;
    gl::i32 m_locView = -1;
    gl::i32 m_locColor = -1;
    gl::i32 m_locLightDir = -1;
    gl::i32 m_locAmbient = -1;
    gl::i32 m_locClipPlane = -1;
    gl::i32 m_locUnlit = -1;
    gl::i32 m_locCameraPos = -1;
    gl::i32 m_locSpecular = -1;
    gl::i32 m_locCascadeMat0 = -1;
    gl::i32 m_locSplits0 = -1;
    gl::i32 m_locCascadeCount = -1;
    gl::i32 m_locShowCascades = -1;
    gl::i32 m_locShadowSize = -1;
    gl::i32 m_locShadowNormalBias = -1;
    gl::i32 m_locDebugShadowClip = -1;

    // BSP lightmapped pass (uv2, no tangents, no shadows)
    gl::Shader m_bsp;
    gl::i32 m_locBspModel = -1;
    gl::i32 m_locBspViewProj = -1;
    gl::i32 m_locBspView = -1;
    gl::i32 m_locBspColor = -1;
    gl::i32 m_locBspLightDir = -1;
    gl::i32 m_locBspClipPlane = -1;
    gl::i32 m_locBspCameraPos = -1;

    // lightmapped PBR pass (uv2, normal map, no CSM, no local lights — see
    // kLmVS/FS's own doc comment for why)
    gl::Shader m_lightmap;
    gl::i32 m_locLmModel = -1;
    gl::i32 m_locLmViewProj = -1;
    gl::i32 m_locLmView = -1;
    gl::i32 m_locLmClipPlane = -1;
    gl::i32 m_locLmLightDir = -1;
    gl::i32 m_locLmCameraPos = -1;
    gl::i32 m_locLmBaseColor = -1;
    gl::i32 m_locLmMetallic = -1;
    gl::i32 m_locLmRoughness = -1;

    // shadow pass (CSM): depth-only views into a depth array, one layer per
    // cascade, consumed by the forward shader
    gl::Shader m_depth;
    gl::i32 m_locDepthMVP = -1;
    gl::Texture m_shadowTex;
    gl::FrameBuffer m_shadowFbo;
    int m_cascades = 0; // 0 = shadows disabled
    int m_shadowSize = 0;
    float m_shadow_distance = 200.f;
    float m_shadowNormalBias = 0.05f;
    float m_shadowPolygonOffsetFactor = 2.5f;
    float m_shadowPolygonOffsetUnits = 4.f;
    int m_debugShadowClip = 0;
    gl::CullMode m_shadowCullMode = gl::CullMode::NONE;
    float m_splits[5] = {};
    Mat4 m_cascadeMat[4];
    bool m_show_cascades = false;
    bool m_shadows_active = true;
    std::vector<RenderItem> m_shadow_items; // reused across frames

    // local lights (point/spot): depth pass writing linear distance
    gl::Shader m_pointDepth;
    gl::i32 m_locPDModel = -1;
    gl::i32 m_locPDLightVP = -1;
    gl::i32 m_locPDLightPos = -1;
    gl::i32 m_locPDRange = -1;
    gl::i32 m_locPointCount = -1;
    gl::i32 m_locPointPosRange0 = -1;
    gl::i32 m_locPointColor0 = -1;
    gl::i32 m_locSpotCount = -1;
    gl::i32 m_locSpotPosRange0 = -1;
    gl::i32 m_locSpotDirInner0 = -1;
    gl::i32 m_locSpotColorOuter0 = -1;
    gl::i32 m_locSpotShadowSlot0 = -1;
    gl::i32 m_locSpotShadowMat0 = -1;
    std::vector<LightNode*> m_lights; // reused across frames
    Mat4 m_spotShadowMat[2];

    // water surface pass
    gl::Shader m_water;
    gl::i32 m_locWModel = -1;
    gl::i32 m_locWViewProj = -1;
    gl::i32 m_locWCameraPos = -1;
    gl::i32 m_locWLightDir = -1;
    gl::i32 m_locWTime = -1;
    gl::i32 m_locWColor = -1;
    gl::i32 m_locWDistortion = -1;
    gl::i32 m_locWTiling = -1;
    gl::i32 m_locWColorMix = -1;
    gl::i32 m_locWCamPlanes = -1;

    // mirror surface pass (reflection-only, no waves/refraction)
    gl::Shader m_mirror;
    gl::i32 m_locMModel = -1;
    gl::i32 m_locMViewProj = -1;
    gl::i32 m_locMCameraPos = -1;
    gl::i32 m_locMTint = -1;
    gl::i32 m_locMReflectivity = -1;
    gl::i32 m_locMNormal = -1;

    // reflective mesh pass (live per-instance environment cubemap)
    gl::Shader m_reflective;
    gl::i32 m_locRModel = -1;
    gl::i32 m_locRViewProj = -1;
    gl::i32 m_locRCameraPos = -1;
    gl::i32 m_locRBaseColor = -1;
    gl::i32 m_locRReflectivity = -1;

    // PBR pass (metallic/roughness, normal-mapped, sun + CSM shadows only —
    // see PBRMaterial.hpp)
    gl::Shader m_pbr;
    gl::i32 m_locPbrModel = -1;
    gl::i32 m_locPbrViewProj = -1;
    gl::i32 m_locPbrView = -1;
    gl::i32 m_locPbrCameraPos = -1;
    gl::i32 m_locPbrLightDir = -1;
    gl::i32 m_locPbrAmbient = -1;
    gl::i32 m_locPbrBaseColor = -1;
    gl::i32 m_locPbrMetallic = -1;
    gl::i32 m_locPbrRoughness = -1;
    gl::i32 m_locPbrClipPlane = -1;
    // shadow uniforms — mirror m_forward's own (m_locCascadeMat0 etc.)
    gl::i32 m_locPbrCascadeCount = -1;
    gl::i32 m_locPbrShadowSize = -1;
    gl::i32 m_locPbrShadowNormalBias = -1;
    gl::i32 m_locPbrCascadeMat0 = -1;
    gl::i32 m_locPbrSplits0 = -1;

    // debug overlay (positioned quads showing the extra views' textures)
    gl::Shader m_debug;
    gl::i32 m_locDRect = -1;
    gl::i32 m_locDTargetSize = -1;

    // debug overlay: raw shadow-map depth (one array layer) as grayscale
    gl::Shader m_shadowDebug;
    gl::i32 m_locSDRect = -1;
    gl::i32 m_locSDTargetSize = -1;
    gl::i32 m_locSDLayer = -1;
    bool m_show_shadow_map = false;

    // particle billboards: vertices already baked in world space by each
    // ParticleSystemNode, so the shader only applies viewProj
    gl::Shader m_particle;
    gl::i32 m_locPViewProj = -1;
    std::vector<ParticleSystemNode*> m_particleSystems; // reused across frames
    std::vector<DecalSystemNode*> m_decalSystems;       // reused across frames

    // grass: static mesh per node, wind-sway + alpha-cutout shader
    gl::Shader m_grass;
    gl::i32 m_locGViewProj = -1;
    std::vector<GrassSystemNode*> m_grassSystems;       // reused across frames

    // trees: same technique as grass (own shader: atlas-aware, see
    // kTreeVS in SceneShaders.hpp), separate node/system/tuning
    gl::Shader m_tree;
    gl::i32 m_locTreeViewProj = -1;
    std::vector<TreeSystemNode*> m_treeSystems;         // reused across frames
    std::vector<RibbonTrailNode*> m_ribbonTrails;       // reused across frames
    std::vector<BillboardNode*> m_billboards;           // reused across frames
    std::vector<TerrainPagingNode*> m_pagedTerrains;    // reused across frames
    std::vector<SkinnedMeshInstance*> m_skinnedMeshes;   // reused across frames

    // skinned forward pass (bone palette in u_bones[])
    gl::Shader m_skinned;
    gl::i32 m_locSkModel = -1, m_locSkViewProj = -1, m_locSkView = -1;
    gl::i32 m_locSkClipPlane = -1, m_locSkBones0 = -1, m_locSkColor = -1;
    gl::i32 m_locSkLightDir = -1, m_locSkCameraPos = -1, m_locSkSpecular = -1;
    gl::i32 m_locSkAmbient = -1;
    gl::i32 m_locSkCascadeMat0 = -1, m_locSkSplits0 = -1, m_locSkCascadeCount = -1;
    gl::Shader m_skinnedDepth; // characters into the CSM cascades
    gl::i32 m_locSkDepthMVP = -1, m_locSkDepthBones0 = -1;

    // BSP lightmapped instances (collected separately, own shader)
    std::vector<class BspInstance*> m_bspInstances;
    // BSP brush-entity movers (func_door, ...) — same mesh format/shader as
    // BspInstance itself (uv2 lightmap, no tangents), just drawn with their
    // own per-instance world matrix instead of the map's static one.
    std::vector<class BspEntityInstance*> m_bspEntityInstances;

    // sky passes: procedural gradient, cubemap skybox, equirect skydome
    gl::Shader m_sky;
    gl::Shader m_skyboxShader;
    gl::Shader m_skydomeShader;
    bool m_sky_enabled = false;
    gl::Texture* m_skybox = nullptr;  // not owned
    gl::Texture* m_skydome = nullptr; // not owned

    // post chain: HDR scene target -> (ssao) -> (godrays) -> tonemap -> screen
    bool ensure_post_targets(int w, int h);
    gl::Shader m_tonemap;
    gl::Shader m_godray;
    gl::FrameBuffer m_hdrFbo, m_pingFbo;
    gl::Texture m_hdrColor, m_hdrDepth, m_pingColor;
    // view-space normal G-buffer (COLOR1 of m_hdrFbo), written by the
    // forward mesh/skinned pass alongside m_hdrColor — lets SSAO read real
    // normals instead of reconstructing them from depth derivatives, which
    // goes noisy at distance/grazing angles. RGB16F so a zero vector (the
    // clear value) is an unambiguous "nothing wrote here" sentinel; passes
    // that don't write it (terrain/BSP/water) fall back to the old
    // depth-derivative path for their pixels.
    gl::Texture m_hdrNormal;
    int m_postW = 0, m_postH = 0;

    // set only during render_fit(): where the actual screen framebuffer's
    // viewport is offset to (letterbox/crop) and, since that rect is
    // scaled up/down from the virtual render resolution, how big it
    // actually is on screen — every internal pass that targets an
    // offscreen FBO stays at (0,0,virtualW,virtualH) as usual, only the
    // couple of passes that draw straight to the window (draw_view when
    // v.target is null, and the post chain's final tonemap-to-screen)
    // need the fitted size, otherwise they'd blit the HDR/backbuffer
    // texture into a same-size unscaled viewport instead of stretching it
    // to fill the fitted rect. render() (the plain entry point) leaves
    // m_outputW/H at 0, which the two blit sites treat as "use the
    // passed-in virtual size", so every existing caller is unaffected.
    int m_outputX = 0, m_outputY = 0;
    int m_outputW = 0, m_outputH = 0;
    bool m_post_enabled = false;
    bool m_godrays_enabled = false;
    float m_exposure = 3.4f;

    // bloom: bright-pass extract at half-res, then a small mip chain
    // (each level half the previous) — a single small-radius gaussian blur
    // per level looks like a thin edge glow, not a soft halo, because it
    // can't reach far in pixel terms; downsampling first means the same
    // handful of taps covers a much bigger fraction of the image at each
    // level. Each level is blurred (separable: horizontal then vertical),
    // then the chain is summed back together smallest-to-largest — each
    // upsample is just sampling the smaller texture at the bigger level's
    // UVs, so the hardware's bilinear filter does the upsample for free.
    // The level-0-sized combined result is what gets composited onto the
    // full-res color chain.
    static const int kBloomMips = 4;
    gl::Shader m_bloomExtract, m_bloomDownsample, m_bloomBlur, m_bloomUpsample, m_bloomComposite;
    // m_bloomColor[i]: level i's image — extract/downsample writes it, then
    // the blur pass ends by writing the blurred result back into it too, so
    // after the blur step it always means "level i, blurred". m_bloomBlurFbo/
    // Color[i] is scratch: the blur's horizontal-pass target, then reused as
    // the upsample-add pass's output target on the way back down the chain.
    gl::FrameBuffer m_bloomFbo[kBloomMips], m_bloomBlurFbo[kBloomMips];
    gl::Texture m_bloomColor[kBloomMips], m_bloomBlurColor[kBloomMips];
    int m_bloomMipW[kBloomMips] = {}, m_bloomMipH[kBloomMips] = {};
    bool m_bloom_enabled = false;
    float m_bloomThreshold = 1.0f;
    float m_bloomIntensity = 0.35f;

    // ssao: raw hemisphere-kernel AO into m_ssaoColor, then blurred+composited
    // straight into the ping-pong color chain (see render())
    gl::Shader m_ssao, m_ssaoBlur;
    gl::FrameBuffer m_ssaoFbo;
    gl::Texture m_ssaoColor, m_ssaoNoise;
    bool m_ssao_enabled = false;
    float m_ssaoRadius = 0.5f;
    float m_ssaoStrength = 0.8f; // softer default — less visible if any tiling residue remains

    // ocean surface pass (Gerstner shader );
    // uniforms are set by name — the pass runs once per ocean per frame
    gl::Shader m_oceanShader;
    bool m_ocean_ready = false;

    gl::Texture m_white;    // 1x1 fallback so u_diffuse always samples something
    gl::Texture m_gray;     // 1x1 neutral detail map (forward shader's convention)
    gl::Texture m_flatNormal; // 1x1 (0.5,0.5,1.0) — PBRMaterial's fallback normal map
    // BSP shader's own lightmap convention is `albedo * lm * 6.0` (kBSP_FS)
    // — a different multiply than the forward shader's, so m_gray's 0.5
    // isn't neutral here (would still blow out 3x). Surfaces with no real
    // lightmap (lm_index==-1: sky, lava, any fullbright/unlit shader) need
    // ~1/6 instead, so albedo*1/6*6.0 == albedo — the true, unlit color,
    // not a bloom-white wash.
    gl::Texture m_bspNeutralLM;
    std::vector<class LensFlareNode*> m_lensflares; // reused across frames

    // terrain shader (texture splatting)
    gl::Shader m_terrainShader;
    gl::i32 m_locTModel = -1;
    gl::i32 m_locTViewProj = -1;
    gl::i32 m_locTView = -1;
    gl::i32 m_locTLightDir = -1;
    gl::i32 m_locTAmbient = -1;
    gl::i32 m_locTClipPlane = -1;

    Vec3 m_clearColor = Vec3(0.5f, 0.65f, 0.8f);
    Vec3 m_lightDir = Vec3(0.5f, -1.0f, 0.3f);
    Vec3 m_ambientColor = Vec3(0.30f, 0.30f, 0.32f);
    std::vector<MaterialGroup> m_materialGroups; // reused across views — see draw_view's opaque loop
    std::vector<WaterNode*> m_waters;   // reused across frames
    std::vector<MirrorNode*> m_mirrors; // reused across frames
    std::vector<RenderItem> m_reflective_scan; // scratch for capture_reflective_materials
    int m_last_items = 0;
    double m_lastCollectMs = 0.0;
    gl::RenderStats m_frameStats;
    gl::Batch m_statsBatch; // lazy-init 2D batch for the stats panel
    bool m_statsBatchReady = false;
    gl::Batch m_gizmoBatch; // lazy-init 3D batch for light gizmos
    bool m_gizmoBatchReady = false;
    bool m_show_light_gizmos = false;
    bool m_show_octree_debug = false;
    bool m_show_mesh_bounds = false;
    MeshInstance* m_debugSurfaceInst = nullptr;
    int m_debugSurfaceIndex = -1;
    bool m_wireframe = false;
    bool m_show_stats = false;
    gl::u64 m_lastFrameNs = 0; // render()-to-render() clock for the fps line
    float m_smoothMs = 0.f;    // exponentially smoothed frame time
    bool m_ready = false;
    SceneOctree m_octree;
    bool m_octree_built = false;
    bool m_octree_enabled = true;
    bool m_debug_views = false;
};
