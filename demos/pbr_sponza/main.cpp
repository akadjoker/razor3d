// PBR Sponza demo: same mesh/scale/shadow setup as demos/sponza (Blinn-Phong
// reference), but every surface gets a PBRMaterial instead — metallic/
// roughness Cook-Torrance lighting with real tangent-space normal mapping,
// using the sponza_*_ddn.tga normal maps that ship in assets/sponza/textures
// but were never wired up anywhere else in the engine. Sun + CSM shadows
// only (see PBRMaterial.hpp) — no torches/point lights in this pass.
//
// The normal map filename is derived from the diffuse filename by
// convention (sponza_arch_diff.tga -> sponza_arch_ddn.tga): sponza.h3d's
// own material table only ever recorded the diffuse texture (the exporter's
// normal-map read path is commented out), so there's nothing to read it
// from — this demo intentionally does NOT touch the exporter/re-export the
// asset, just probes the textures folder directly.
//
// Controls: WASD/QE + mouse, LSHIFT fast, F9 stats, F10 gif, ESC quit.
// Env: COREGL_METALLIC=<0..1> (default 0.0), COREGL_ROUGHNESS=<0..1>
// (default 0.6).

#include "demo_app.hpp"
#include "demo_fly.hpp"
#include <scene/Scene.hpp>
#include <scene/SceneRenderer.hpp>
#include <scene/PBRMaterial.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/MeshLoader.hpp>
#include <scene/Mesh.hpp>
#include <scene/AssetManager.hpp>
#include <scene/Filesystem.hpp>
#include <chrono>

static std::string deriveNormalMapName(const std::string& diffuseName)
{
    const std::string marker = "_diff.";
    size_t pos = diffuseName.find(marker);
    if (pos == std::string::npos) return std::string();
    return diffuseName.substr(0, pos) + "_ddn." + diffuseName.substr(pos + marker.size());
}

int main(int argc, char** argv)
{
    const int maxFrames = (argc > 1) ? atoi(argv[1]) : 0;
    const float metallicDefault = getenv("COREGL_METALLIC") ? (float)atof(getenv("COREGL_METALLIC")) : 0.f;
    const float roughnessDefault = getenv("COREGL_ROUGHNESS") ? (float)atof(getenv("COREGL_ROUGHNESS")) : 0.6f;

    DemoApp app;
    if (!app.Create("coregl - pbr sponza")) return 1;
    printf("controls: WASD/QE + mouse | LSHIFT fast | F9 stats | P print camera | X toggle shadows | "
           "C cascade colors | F10 gif\n");

    SceneRenderer renderer;
    if (!renderer.init())
    {
        fprintf(stderr, "renderer init failed\n");
        app.Destroy();
        return 1;
    }
    renderer.set_light_dir(Vec3(0.4f, -0.8f, 0.3f));
    renderer.set_sky_enabled(true);
    // same scene-relative shadow tuning as demos/sponza — see its comment
    renderer.enable_shadows(2, 1024, 30.f);
    if (getenv("COREGL_STATS")) renderer.set_show_stats(true);
    if (getenv("COREGL_CASCADES")) renderer.set_show_cascades(true);

    Scene scene;
    assets::AssetManager& assets = assets::AssetManager::instance();

    auto t0 = std::chrono::steady_clock::now();
    Mesh sponzaMesh;
    std::vector<MeshLoader::MaterialDesc> matDescs;
    if (!MeshLoader::load("assets/sponza/sponza.h3d", sponzaMesh, &matDescs))
    {
        fprintf(stderr, "sponza load failed\n");
        return 1;
    }
    auto t1 = std::chrono::steady_clock::now();
    sponzaMesh.upload();
    auto t2 = std::chrono::steady_clock::now();

    const double parseMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double uploadMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    printf("sponza: %u surfaces, %u verts, %u indices | parse %.1fms, upload %.1fms\n",
           (unsigned)sponzaMesh.surfaces().size(), sponzaMesh.vertex_count(), sponzaMesh.index_count(),
           parseMs, uploadMs);

    // one PBRMaterial per material slot: diffuse loaded as before, normal
    // map probed by filename convention (sponza.h3d never recorded one —
    // see the file header comment) and skipped when it doesn't exist,
    // rather than letting AssetManager fall back to its checkerboard
    // texture (wrong for a normal map: decode(checkerboard)*2-1 is garbage
    // normals, not a neutral flat surface).
    std::vector<Material*> materials;
    materials.reserve(matDescs.size());
    int normalMapsFound = 0;
    for (const MeshLoader::MaterialDesc& md : matDescs)
    {
        PBRMaterial* mat = scene.own_material(new PBRMaterial(md.diffuse));
        mat->metallic = metallicDefault;
        mat->roughness = roughnessDefault;
        if (!md.textures.empty())
        {
            const std::string& diffuseName = md.textures[0];
            std::string diffusePath = "assets/sponza/textures/" + diffuseName;
            mat->diffuse = assets.loadTexture(diffuseName.c_str(), diffusePath.c_str());

            std::string normalName = deriveNormalMapName(diffuseName);
            if (!normalName.empty())
            {
                std::string normalPath = "assets/sponza/textures/" + normalName;
                if (fs::getFilesystem().exists(normalPath.c_str()))
                {
                    mat->normal_map = assets.loadTexture(normalName.c_str(), normalPath.c_str());
                    ++normalMapsFound;
                }
            }
        }
        materials.push_back(mat);
    }
    printf("pbr_sponza: %d/%d materials have a normal map | metallic=%.2f roughness=%.2f\n",
           normalMapsFound, (int)matDescs.size(), metallicDefault, roughnessDefault);

    MeshInstance* sponza = scene.root().create_child<MeshInstance>("sponza");
    sponza->set_mesh(&sponzaMesh);
    sponza->set_materials(materials);
    sponza->set_scale(0.01f); // sponza.h3d is authored in cm-ish units

    Camera3D* camera = scene.root().create_child<Camera3D>("fly");
    camera->set_perspective(60.f, 0.05f, 100.f);
    camera->set_position(0.f, 3.f, 0.f);

    scene.set_active_camera(camera);
    scene.ready();

    FlyCam fly;
    fly.speed = 6.f;
    gl::u64 lastTicks = SDL_GetPerformanceCounter();
    const gl::u64 freq = SDL_GetPerformanceFrequency();
    float timeOfDay = getenv("COREGL_TOD") ? (float)atof(getenv("COREGL_TOD")) : 0.9f;

    renderer.build_spatial_index(scene);
    renderer.set_use_spatial_index(true);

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
                if (ev.key.keysym.sym == SDLK_x)
                {
                    static bool on = true;
                    on = !on;
                    renderer.set_shadows_active(on);
                    printf("shadows: %s\n", on ? "ON" : "off");
                }
                if (ev.key.keysym.sym == SDLK_c)
                {
                    static bool on = false;
                    on = !on;
                    renderer.set_show_cascades(on);
                    printf("cascade debug colors: %s\n", on ? "ON" : "off");
                }
                if (ev.key.keysym.sym == SDLK_p)
                {
                    Vec3 p = camera->get_position();
                    printf("camera pos (%.2f, %.2f, %.2f) yaw=%.3f pitch=%.3f\n", p.x, p.y, p.z,
                           fly.yaw, fly.pitch);
                }
                if (ev.key.keysym.sym == SDLK_F10)
                {
                    int gw, gh;
                    app.DrawableSize(&gw, &gh);
                    app.gif.Toggle(gw, gh);
                }
            }
            fly.handle(ev);
        }
        if (!running) break;

        gl::u64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - lastTicks) / (double)freq);
        lastTicks = now;
        if (dt > 0.1f) dt = 0.1f;

        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        if (keys[SDL_SCANCODE_T]) timeOfDay += dt * 0.4f;
        if (keys[SDL_SCANCODE_G]) timeOfDay -= dt * 0.4f;
        Vec3 sunDir = Vec3(cosf(timeOfDay) * 0.8f, sinf(timeOfDay), 0.35f).normalized();
        renderer.set_light_dir(sunDir * -1.f);

        fly.apply(camera, dt);
        scene.update(dt);

        int w, h;
        app.DrawableSize(&w, &h);
        renderer.render(scene, w, h);
        if (getenv("COREGL_OCTREE_DIAG") && frame % 60 == 0)
            printf("DEBUG collect %.4fms | items: %d | octree: %s\n", renderer.last_collect_ms(),
                   renderer.last_item_count(), renderer.use_spatial_index() ? "on" : "off");
        app.EndFrame();

        ++frame;
        if (maxFrames > 0 && frame >= maxFrames) running = false;
    }

    if (getenv("COREGL_GIF_AUTOSTART")) app.gif.Toggle(0, 0);
    printf("frames: %d\n", frame);
    sponzaMesh.release_gpu();
    scene.release_gpu();
    assets.release();
    renderer.release();
    app.Destroy();
    return 0;
}
