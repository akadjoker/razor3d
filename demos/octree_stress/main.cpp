// SceneOctree stress test: scatters thousands of primitive MeshInstances over
// a large area to prove the object-level octree (scene/SceneOctree.hpp) cuts
// collect() cost vs. the plain Node-tree walk, without changing what's drawn.
// Also doubles as a stress test for SceneRenderer's grouped collection
// (Scene::collect_grouped -> MaterialGroup, see Scene.hpp): COREGL_MATERIALS
// controls how many distinct Materials the instances are spread across —
// few materials/many instances each is grouping's ideal case (most of the
// state-change-minimization benefit), COREGL_MATERIALS=<instance count>
// gives every instance its own unique material (grouping's worst case, one
// group per item — tests collect_grouped's per-material map overhead with
// zero payoff from it, same shape flat-list collection always had).
//
// COREGL_LAYOUT picks how those materials are laid out in SPACE, which is
// the other axis that matters for the octree+grouping combo:
//   interleave (default) — round-robin assignment, so a single material's
//     instances are scattered across the whole world. Any frustum slice
//     touches most groups at once, each only partially — worst case for
//     octree locality, closest to a "random" scene.
//   cluster — the grid is cut into spatial blocks, one material per block,
//     so a material's instances sit next to each other in world space.
//     A frustum slice tends to hit fewer groups, each more fully — best
//     case for octree locality (whole groups cull in/out together), closer
//     to how a real level's material assignment usually looks (a building
//     facade, a terrain patch).
//
// Controls: WASD/QE + mouse, LSHIFT fast, O toggle octree culling,
// G toggle octree debug boxes, F9 stats, F10 gif, ESC quit.
// Env: COREGL_GRID=<n> (default 140, ~19600 instances), COREGL_MATERIALS=<n>
// (default 3), COREGL_LAYOUT=interleave|cluster (default interleave).

#include "demo_app.hpp"
#include "demo_fly.hpp"
#include <scene/Scene.hpp>
#include <scene/SceneRenderer.hpp>
#include <scene/Material.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/AssetManager.hpp>
#include <scene/SceneOctree.hpp>
#include <scene/Camera3D.hpp>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>

int main(int argc, char** argv)
{
    const int maxFrames = (argc > 1) ? atoi(argv[1]) : 0;
    const int gridN = getenv("COREGL_GRID") ? atoi(getenv("COREGL_GRID")) : 140; // ~19600 instances
    const int materialCount = getenv("COREGL_MATERIALS") ? atoi(getenv("COREGL_MATERIALS")) : 3;
    const char* layoutEnv = getenv("COREGL_LAYOUT");
    const bool clustered = layoutEnv && strcmp(layoutEnv, "cluster") == 0;

    DemoApp app;
    if (!app.Create("coregl - octree stress")) return 1;

    SceneRenderer renderer;
    if (!renderer.init())
    {
        fprintf(stderr, "renderer init failed\n");
        app.Destroy();
        return 1;
    }
    renderer.set_light_dir(Vec3(0.4f, -0.7f, 0.3f));
    renderer.set_sky_enabled(true);

    Scene scene;
    assets::AssetManager& assets = assets::AssetManager::instance();

    Mesh* cube = assets.createCube("cube", 1.6f, 1.6f, 1.6f);
    Mesh* sphere = assets.createSphere("sphere", 1.0f);
    Mesh* cyl = assets.createCylinder("cylinder", 0.7f, 2.0f);

    // materialCount distinct Materials, hue-cycled so they're visually
    // distinguishable — real color values don't matter for the stress
    // test, only the COUNT does (see collect_grouped's per-material map)
    std::vector<Material*> mats;
    mats.reserve(materialCount);
    for (int i = 0; i < materialCount; ++i)
    {
        float hue = (float)i / (float)(materialCount > 1 ? materialCount : 1);
        float r = 0.3f + 0.6f * fabsf(fmodf(hue * 6.f + 0.f, 6.f) - 3.f) / 3.f;
        float g = 0.3f + 0.6f * fabsf(fmodf(hue * 6.f + 2.f, 6.f) - 3.f) / 3.f;
        float b = 0.3f + 0.6f * fabsf(fmodf(hue * 6.f + 4.f, 6.f) - 3.f) / 3.f;
        mats.push_back(scene.create_material(r, g, b));
    }

    // clustered layout: cut the grid into ~sqrt(materialCount) x
    // ~sqrt(materialCount) spatial blocks, one material per block, so each
    // material's instances stay contiguous in world space instead of
    // round-robin scattered — see COREGL_LAYOUT doc comment above.
    const int blocksPerRow = clustered ? (int)ceilf(sqrtf((float)materialCount)) : 1;
    const int blockSize = clustered ? (int)ceilf((float)gridN / (float)blocksPerRow) : 1;

    const float spacing = 14.f; // world units between instances
    srand(1234);
    int count = 0;
    for (int gz = 0; gz < gridN; ++gz)
    {
        for (int gx = 0; gx < gridN; ++gx)
        {
            float jitter_x = ((rand() % 1000) / 1000.f - 0.5f) * spacing * 0.6f;
            float jitter_z = ((rand() % 1000) / 1000.f - 0.5f) * spacing * 0.6f;
            float x = (gx - gridN * 0.5f) * spacing + jitter_x;
            float z = (gz - gridN * 0.5f) * spacing + jitter_z;

            int pick = (gx + gz * 7) % 3;
            Mesh* mesh = pick == 0 ? cube : (pick == 1 ? sphere : cyl);
            int matIdx;
            if (clustered)
            {
                int bx = gx / blockSize;
                int bz = gz / blockSize;
                matIdx = (bz * blocksPerRow + bx) % materialCount;
            }
            else
                matIdx = count % materialCount;
            Material* mat = mats[(size_t)matIdx];

            MeshInstance* inst = scene.root().create_child<MeshInstance>("inst");
            inst->set_mesh(mesh);
            inst->set_material(mat);
            inst->set_position(x, 1.f, z);
            ++count;
        }
    }
    printf("octree_stress: %d instances, %d materials (%s), scattered over %.0fx%.0f world units\n",
           count, materialCount, clustered ? "clustered" : "interleaved", gridN * spacing,
           gridN * spacing);

    Camera3D* camera = scene.root().create_child<Camera3D>("fly");
    camera->set_perspective(60.f, 0.1f, 400.f);
    camera->set_position(0.f, 6.f, 20.f);

    scene.set_active_camera(camera);
    scene.ready();

    renderer.build_spatial_index(scene);
    renderer.set_use_spatial_index(!getenv("COREGL_NO_OCTREE"));
    if (getenv("COREGL_SHOW_OCTREE")) renderer.set_show_octree_debug(true);

    // old scene vs new scene benchmark: same octree/frustum, two collection
    // paths — the OLD one (flat Scene::collect() + stable_sort by material,
    // what the renderer used to do right before drawing) against the NEW
    // one (Scene::collect_grouped(), grouped as it's collected). This is
    // the actual "cirmnos scenas antiga vs nova" comparison, independent of
    // whatever the renderer's own draw_view() does internally.
    SceneOctree benchOctree;
    benchOctree.build(&scene.root());
    std::vector<RenderItem> oldItems;
    std::vector<MaterialGroup> newGroups;

    printf("controls: WASD/QE + mouse | LSHIFT fast | O toggle octree culling | "
           "G octree debug boxes | F9 stats | F10 gif | ESC quit\n");

    FlyCam fly;
    fly.speed = 30.f;
    gl::u64 lastTicks = SDL_GetPerformanceCounter();
    const gl::u64 freq = SDL_GetPerformanceFrequency();

    if (getenv("COREGL_GIF_AUTOSTART"))
    {
        int gw, gh;
        app.DrawableSize(&gw, &gh);
        app.gif.Toggle(gw, gh);
    }

    int frame = 0;
    bool running = true;
    while (running)
    {
        SDL_Event ev;
        while (SDL_PollEvent(&ev))
        {
            if (ev.type == SDL_QUIT) running = false;
            if (ev.type == SDL_KEYDOWN)
            {
                if (ev.key.keysym.sym == SDLK_ESCAPE) running = false;
                if (ev.key.keysym.sym == SDLK_F9)
                    renderer.set_show_stats(!renderer.show_stats());
                if (ev.key.keysym.sym == SDLK_F10)
                {
                    int gw, gh;
                    app.DrawableSize(&gw, &gh);
                    app.gif.Toggle(gw, gh);
                }
                if (ev.key.keysym.sym == SDLK_o)
                {
                    bool on = !renderer.use_spatial_index();
                    renderer.set_use_spatial_index(on);
                    printf("octree culling: %s\n", on ? "ON" : "off (naive tree walk)");
                }
                if (ev.key.keysym.sym == SDLK_g)
                {
                    static bool on = false;
                    on = !on;
                    renderer.set_show_octree_debug(on);
                    printf("octree debug boxes: %s\n", on ? "ON" : "off");
                }
            }
            fly.handle(ev);
        }
        if (!running) break;

        gl::u64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - lastTicks) / (double)freq);
        lastTicks = now;
        if (dt > 0.1f) dt = 0.1f;

        fly.apply(camera, dt);
        scene.update(dt);

        int w, h;
        app.DrawableSize(&w, &h);

        auto t0 = std::chrono::steady_clock::now();
        renderer.render(scene, w, h);
        auto t1 = std::chrono::steady_clock::now();
        app.EndFrame();

        if (frame % 60 == 0)
        {
            double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            printf("frame %d: render %.2fms | collect %.4fms | items: %d | octree: %s\n", frame,
                   ms, renderer.last_collect_ms(), renderer.last_item_count(),
                   renderer.use_spatial_index() ? "on" : "off");

            // old scene (flat collect + sort-after) vs new scene (grouped
            // from collection) — same frustum/octree, only the sink differs
            Frustum frustum;
            frustum.build(camera->get_view_matrix(), camera->get_projection_matrix());

            auto oldT0 = std::chrono::steady_clock::now();
            oldItems.clear();
            scene.collect(oldItems, &frustum, &benchOctree);
            std::stable_sort(oldItems.begin(), oldItems.end(),
                             [](const RenderItem& a, const RenderItem& b) { return a.material < b.material; });
            auto oldT1 = std::chrono::steady_clock::now();
            double oldMs = std::chrono::duration<double, std::milli>(oldT1 - oldT0).count();

            auto newT0 = std::chrono::steady_clock::now();
            scene.collect_grouped(newGroups, &frustum, &benchOctree);
            auto newT1 = std::chrono::steady_clock::now();
            double newMs = std::chrono::duration<double, std::milli>(newT1 - newT0).count();

            printf("  old scene (flat+sort): %.4fms | new scene (grouped): %.4fms | groups: %d\n",
                   oldMs, newMs, (int)newGroups.size());
        }

        ++frame;
        if (maxFrames > 0 && frame >= maxFrames) running = false;
    }

    if (getenv("COREGL_GIF_AUTOSTART")) app.gif.Toggle(0, 0);
    printf("frames: %d\n", frame);
    scene.release_gpu();
    assets.release();
    renderer.release();
    app.Destroy();
    return 0;
}
