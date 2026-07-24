// Urban Tactics — test scene: a real Quake3 city level converted offline
// (tools/bspx_to_h3d.py, from tmp/apocalyx/demos/UrbanTactics.lua's
// city.bsx — an Apocalyx-engine-specific flattened BSP dump, not idTech3
// IBSP) into a static coregl .h3d mesh, walked around by a genuine Q3
// player model (spacemarine40k: lower/upper/head .MD3, tag-attached,
// animated via the engine's native MD3/MorphMeshInstance pipeline — no
// new engine code for the character at all).
//
// Controls: WASD move (always the player, even in free cam), SHIFT run,
//           mouse aim (small clamped cone — fixed third-person over-the-
//           shoulder, not a free-look camera), left click fire (works in
//           both camera modes), TAB free-fly debug camera (arrows to
//           move, hold RIGHT mouse to look, Q/E up/down — plain Node3D/
//           Camera3D calls, not the demos/ FlyCam helper: this game is
//           meant to stand on its own, engine nodes only, same as it'd
//           have to in a real shipped game), F10 gif, ESC quit.

#include "demo_app.hpp"
#include "QuakeAssets.hpp"
#include "audio.hpp"
#include "CityGraph.hpp"
#include "Waypoints.hpp"
#include <coregl/gl_batch.hpp>
#include <scene/AssetManager.hpp>
#include <scene/BillboardNode.hpp>
#include <scene/Camera3D.hpp>
#include <scene/Collision.hpp>
#include <scene/DecalSystemNode.hpp>
#include <scene/LightNode.hpp>
#include <scene/Material.hpp>
#include <scene/Mesh.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/MorphMeshInstance.hpp>
#include <scene/ParticleSystemNode.hpp>
#include <scene/Scene.hpp>
#include <scene/SceneRenderer.hpp>
#include <scene/TagAttachment.hpp>
#include <scene/ViewportFit.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static const char* kAssetDir = "games/urbantactics/assets/";
static const char* kMarineDir = "games/urbantactics/assets/marine/";
static const char* kGunDir = "games/urbantactics/assets/machinegun/";

// Free-fly debug camera: mouse-drag look + WASD/QE move, built directly on
// Camera3D/Node3D (set_euler/advance/strafe/move_global) rather than
// demos/demo_fly.hpp's FlyCam — this game is meant to exercise the engine
// the way a real shipped game's own code would, not lean on demo
// scaffolding for something as basic as a debug camera.
struct DebugFlyCam
{
    float yaw = 0.f, pitch = -0.15f;
    float speed = 25.f;
    bool looking = false;

    void handle(const SDL_Event& ev)
    {
        // right-click, not left — left-click fires the weapon in BOTH
        // camera modes now, so it can't also be the free-cam look-hold
        if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_RIGHT) looking = true;
        if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_RIGHT) looking = false;
        if (ev.type == SDL_MOUSEMOTION && looking)
        {
            yaw -= (float)ev.motion.xrel * 0.005f;
            pitch -= (float)ev.motion.yrel * 0.005f;
            if (pitch > 1.55f) pitch = 1.55f;
            if (pitch < -1.55f) pitch = -1.55f;
        }
    }

    void apply(Camera3D* cam, float dt)
    {
        cam->set_euler(Vec3(pitch, yaw, 0.f));
        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        float v = keys[SDL_SCANCODE_LSHIFT] ? speed * 4.f : speed;
        // arrow keys, not WASD — WASD stays the player's the whole time,
        // free-cam or not, so you can watch the player do its thing from
        // outside instead of it freezing whenever you look away from it
        if (keys[SDL_SCANCODE_UP]) cam->advance(v * dt);
        if (keys[SDL_SCANCODE_DOWN]) cam->advance(-v * dt);
        if (keys[SDL_SCANCODE_LEFT]) cam->strafe(-v * dt);
        if (keys[SDL_SCANCODE_RIGHT]) cam->strafe(v * dt);
        if (keys[SDL_SCANCODE_Q]) cam->move_global(Vec3(0.f, -v * dt, 0.f));
        if (keys[SDL_SCANCODE_E]) cam->move_global(Vec3(0.f, v * dt, 0.f));
    }
};


static MorphMeshInstance* load_part(Node* parent, const char* name, const char* md3File,
                                    const char* skinFile)
{
    assets::AssetManager& assets = assets::AssetManager::instance();
    MorphKeyframes keyframes;
    std::vector<Material*> mats;
    MorphTags tags;
    std::string path = std::string(kMarineDir) + md3File;
    Mesh* loaded = assets.load_md3_mesh(name, path.c_str(), keyframes, mats, &tags, kMarineDir);
    if (!loaded)
    {
        fprintf(stderr, "failed to load %s\n", path.c_str());
        return nullptr;
    }
    apply_skin_textures(mats, std::string(kMarineDir) + skinFile, kMarineDir, name);

    MorphMeshInstance* inst = parent->create_child<MorphMeshInstance>(name);
    inst->set_anim_data(loaded, std::move(keyframes), std::move(tags));
    inst->set_materials(mats);
    return inst;
}

 
// Closest point on segment [a,b] to `center`, compared against `radius` —
// used instead of a plain endpoint check for bullet-vs-person hits.
// Bullets travel ~1 world unit/frame at kBulletSpeed, well past
// kEnemyHitRadius/kPlayerHitRadius (~0.4-0.5) — testing only where the
// bullet ENDED that frame let it tunnel straight through a target whenever
// the closest approach fell mid-segment instead of exactly at the frame's
// endpoint (most shots at any real distance/angle), which read as "bullets
// doing nothing" even though they were visually flying at the target.
// Returns the closest point on segment [a,b] to `center` — the actual
// nearest-approach point, used both to test against `radius` and (on a
// hit) as a more accurate impact position than the segment's raw endpoint.
static Vec3 closest_point_on_segment(const Vec3& a, const Vec3& b, const Vec3& center)
{
    Vec3 seg = b - a;
    float segLenSq = seg.length_squared();
    float t = segLenSq > 1e-8f ? (center - a).dot(seg) / segLenSq : 0.f;
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    return a + seg * t;
}

// Legs/torso/head hit spheres instead of one big torso-only sphere —
// matches the marine rig's actual shape (feet at e.pos, ~1 world unit
// tall) far more practically than a single sphere that either misses low
// shots or extends past the head. Same damage for any zone today; a
// headshot bonus would be a trivial follow-up if wanted, not added here
// (keeps this fix scoped to hit registration, not balance).
struct HitZone
{
    float heightOffset;
    float radius;
};
static const HitZone kEnemyHitZones[3] = {
    {0.35f, 0.28f}, // legs
    {0.75f, 0.32f}, // torso
    {1.12f, 0.2f},  // head
};

// Tests segment [a,b] against every zone centered on `base` (e.g. an
// enemy's feet position); on a hit, outImpact is the closest point on the
// segment to whichever zone matched (for particle placement).
static bool segment_hits_person(const Vec3& a, const Vec3& b, const Vec3& base, Vec3& outImpact)
{
    for (const HitZone& zone : kEnemyHitZones)
    {
        Vec3 center = base + Vec3(0.f, zone.heightOffset, 0.f);
        Vec3 closest = closest_point_on_segment(a, b, center);
        if ((closest - center).length() < zone.radius)
        {
            outImpact = closest;
            return true;
        }
    }
    return false;
}

static void emit_bullet_impact(DecalSystemNode* decals, ParticleSystemNode* sparks, const Vec3& pos,
                               const Vec3& normal)
{
    decals->add(pos, normal, Vec2(0.12f, 0.12f), Vec4(1.f, 1.f, 1.f, 1.f), 25.f);
    sparks->set_position(pos + normal * 0.05f);
    sparks->setEmissionDirection(normal);
    sparks->emitBurst(14);
}

// A bullet landing on a person (player or enemy), not a wall: no decal
// (nothing to stick a bullet-hole texture to), a bigger red burst instead
// of the yellow wall spark — see hitFx's setup in main().
static void emit_hit_feedback(ParticleSystemNode* hitFx, const Vec3& pos)
{
    hitFx->set_position(pos);
    hitFx->setEmissionDirection(Vec3(0.f, 1.f, 0.f));
    hitFx->emitBurst(18);
}

// ── survival mode: killable, respawning enemies (same MD3 rig/tag pipeline
// as the player, see load_part above) — deliberately minimal AI (no
// navmesh exists in the engine): line-of-sight via the same
// CollisionSystem::rayCast the bullets already use, straight-line chase
// when visible, idle otherwise. See spawn_enemy/update_enemy in main(). ──
struct Enemy
{
    MorphMeshInstance* lower = nullptr;
    MorphMeshInstance* upper = nullptr;
    MorphMeshInstance* head = nullptr;
    MorphMeshInstance* weapon = nullptr;
    TagAttachment* weaponAttach = nullptr;
    BillboardNode* muzzleFlash = nullptr; // toggled visible briefly on fire, same as the player's own
    float muzzleFlashTimer = 0.f;
    PointLight* marker = nullptr; // spawn-point glow; hidden while dead
    Vec3 spawnPos;
    Vec3 pos;
    float yaw = 0.f;
    float health = 0.f;
    bool alive = false;
    float respawnTimer = 0.f; // counts down while dead
    float fireCooldown = 0.f;
    int patrolTarget = 0; // index into the shared waypointList route, see main()
    std::vector<Vec3> path; // current MicroPather route to waypointList[patrolTarget], see CityGraph.hpp
    size_t pathIndex = 0;
};

static const float kEnemyHealth = 75.f;

// Builds one enemy's nodes (lower/upper/head/weapon + a marker light).
// `index` must be unique per enemy: it's used to build unique
// AssetManager mesh-cache names ("enemy0_lower", "enemy1_lower", ...) —
// load_md3_mesh returns early on a cache hit WITHOUT filling in the
// caller's keyframes/materials/tags (see MD3Loader.cpp), so reusing the
// player's own "lower"/"upper"/"head"/"machinegun" names — or the same
// name across enemies — would silently leave later instances with no
// animation data.
static Enemy spawn_enemy(assets::AssetManager& assets, Scene& scene, int index, const Vec3& pos,
                         float modelScale)
{
    Enemy e;
    e.spawnPos = pos;
    e.pos = pos;
    e.health = kEnemyHealth;
    e.alive = true;

    char lowerName[32], upperName[32], headName[32], gunName[32];
    snprintf(lowerName, sizeof(lowerName), "enemy%d_lower", index);
    snprintf(upperName, sizeof(upperName), "enemy%d_upper", index);
    snprintf(headName, sizeof(headName), "enemy%d_head", index);
    snprintf(gunName, sizeof(gunName), "enemy%d_gun", index);

    e.lower = load_part(&scene.root(), lowerName, "lower.MD3", "lower_default.skin");
    if (!e.lower)
    {
        e.alive = false;
        return e;
    }
    e.lower->add_clip("LEGS_IDLE", 187, 197, 15.f, true);
    e.lower->add_clip("LEGS_WALK", 100, 113, 15.f, true);
    e.lower->add_clip("BOTH_DEATH1", 0, 27, 30.f, false);
    e.lower->set_scale(modelScale);
    e.lower->set_position(pos);
    e.lower->play("LEGS_IDLE");

    TagAttachment* torsoAttach = e.lower->create_child<TagAttachment>("torso_attach");
    if (!torsoAttach->attach(e.lower, "tag_torso"))
        fprintf(stderr, "enemy%d: lower.MD3 has no tag_torso\n", index);
    e.upper = load_part(torsoAttach, upperName, "upper.MD3", "upper_default.skin");
    if (e.upper)
    {
        e.upper->add_clip("TORSO_STAND", 159, 159, 30.f, true);
        e.upper->add_clip("TORSO_ATTACK", 161, 161, 30.f, true);
        e.upper->play("TORSO_STAND");

        TagAttachment* headAttach = e.upper->create_child<TagAttachment>("head_attach");
        if (!headAttach->attach(e.upper, "tag_head"))
            fprintf(stderr, "enemy%d: upper.MD3 has no tag_head\n", index);
        e.head = load_part(headAttach, headName, "head.MD3", "head_default.skin");

        e.weaponAttach = e.upper->create_child<TagAttachment>("weapon_attach");
        if (!e.weaponAttach->attach(e.upper, "tag_weapon"))
            fprintf(stderr, "enemy%d: upper.MD3 has no tag_weapon\n", index);

        MorphKeyframes gunAnim;
        std::vector<Material*> gunMats;
        MorphTags gunTags;
        std::string gunPath = std::string(kGunDir) + "machinegun.md3";
        Mesh* gunMesh = assets.load_md3_mesh(gunName, gunPath.c_str(), gunAnim, gunMats, &gunTags, kGunDir);
        if (gunMesh)
        {
            gl::Texture* gunTex = assets.loadTexture(
                "machinegun_diffuse", (std::string(kGunDir) + "machinegun.jpg").c_str());
            for (Material* m : gunMats)
                if (m) m->diffuse = gunTex;
            e.weapon = e.weaponAttach->create_child<MorphMeshInstance>("weapon");
            e.weapon->set_anim_data(gunMesh, std::move(gunAnim), std::move(gunTags));
            e.weapon->set_materials(gunMats);

            // muzzle flash: same tag_flash/BillboardNode setup as the
            // player's own weapon (main()'s muzzleFlash) — was missing
            // before, enemies fired with no visible flash at all
            TagAttachment* flashAttach = e.weapon->create_child<TagAttachment>("flash_attach");
            if (!flashAttach->attach(e.weapon, "tag_flash"))
                fprintf(stderr, "enemy%d: machinegun.md3 has no tag_flash\n", index);
            e.muzzleFlash = flashAttach->create_child<BillboardNode>("flash");
            e.muzzleFlash->texture = assets.loadTexture(
                "machinegun_flash_diffuse", (std::string(kAssetDir) + "gfx/f_machinegun.jpg").c_str());
            e.muzzleFlash->blend = ParticleBlendMode::Additive;
            e.muzzleFlash->set_view_mode(BillboardViewMode::Free);
            e.muzzleFlash->set_size(2.35f, 2.35f);
            e.muzzleFlash->set_color(Vec4(1.f, 0.9f, 0.6f, 0.f));
        }
        else
            fprintf(stderr, "enemy%d: failed to load %s\n", index, gunPath.c_str());
    }

    e.marker = scene.root().create_child<PointLight>("enemy_marker");
    e.marker->set_position(pos + Vec3(0.f, 1.6f, 0.f));
    e.marker->color = Vec3(1.f, 0.25f, 0.2f);
    e.marker->intensity = 1.2f;
    e.marker->range = 4.f;
    e.marker->cast_shadows = false;

    return e;
}

int main(int argc, char** argv)
{
    const int maxFrames = (argc > 1) ? atoi(argv[1]) : 0;

    DemoApp app;
    if (!app.Create("coregl - urban tactics")) return 1;
    printf("controls: WASD move (always) | SHIFT run | mouse aim (clamped) | left click fire "
          "(either cam mode) | TAB free cam (arrows move, RMB look) | L/P page level surface "
          "debug box | R restart after death | F10 gif | ESC\n");
    printf("waypoint editor (free cam only): N place point at cursor | BACKSPACE undo | "
          "DELETE clear all | F5 save to games/urbantactics/assets/patrol.txt\n");

 
    fs::getFilesystem().addFolder("../../../..");
    fs::getFilesystem().addFolder("../../../../..");

    SceneRenderer renderer;
 
    // 120, not 200 — this map's own span is ~188 units; a needlessly
    // large distance stretches each cascade's light-space box past what's
    // actually on screen, wasting texel resolution and depth precision
    if (!renderer.init() || !renderer.enable_shadows(4, 2048, 120.f))
    {
        fprintf(stderr, "renderer init failed\n");
        app.Destroy();
        return 1;
    }
    renderer.set_light_dir(Vec3(-0.35f, -0.75f, -0.45f));
    // default (0.05) is tuned for vehicle/building-scale demos (tens of
    // world units) — this scene's character is ~1 world unit tall, so
    // that push reads as a peter-panning gap at floor/wall contacts. This
    // call went missing during earlier edits and the gap came right back;
    // no amount of moving the floor geometry fixes a shading-side bug.
    renderer.set_shadow_normal_bias(0.01f);
    renderer.set_shadows_active(true);
    renderer.set_sky_enabled(true);
//    renderer.enable_post();
//    renderer.set_bloom_params(1.5f, 0.6f);

    Scene scene;
    assets::AssetManager& assets = assets::AssetManager::instance();

    // ── audio: same audio::Engine (miniaudio-backed) as hoverjet/
    // zekeonyoursix, files copied verbatim (audio.hpp/.cpp, miniaudio.h,
    // stb_vorbis.c) — loaded via fs::getFilesystem() into memory first,
    // same reason as those two: audio::Engine's own createSfx/createMusic
    // hand a raw path straight to miniaudio's file I/O, which only ever
    // sees the process's cwd, so it wouldn't resolve when run from
    // build/games/urbantactics/ the way every other asset already does. ──
    auto loadSound = [&](audio::Engine& eng, const char* path) -> audio::Engine::SoundId {
        scene::ByteArray bytes;
        if (!fs::getFilesystem().readFile(path, bytes))
        {
            fprintf(stderr, "audio: could not read '%s'\n", path);
            return 0;
        }
        return eng.createSfxFromMemory(bytes.data(), bytes.size());
    };
    audio::Engine audioEngine;
    bool audioReady = audioEngine.init();
    audio::Engine::SoundId shotSnd = 0, bootSnd = 0, killSnd = 0;
    audio::Engine::Handle runVoice = 0;
    if (audioReady)
    {
        shotSnd = loadSound(audioEngine, "games/urbantactics/assets/sfx/shot.wav");
        bootSnd = loadSound(audioEngine, "games/urbantactics/assets/sfx/run.wav");
        killSnd = loadSound(audioEngine, "games/urbantactics/assets/sfx/boom.wav");
    }
    else
        fprintf(stderr, "audio: init failed, running without sound\n");
    bool wasMoving = false; // edge-detects isMoving to start/stop the run.wav loop, see main loop

    // building it's standing next to stay proportional to each other
    const float kModelScale = 0.045f;

 
    // hand-edited in Blender (see tools/bspx_to_obj.py) — the spike
    // triangle and the shadow peter-panning gap were fixed by hand on the
    // geometry itself, not chased further through shader/shadow-pass bias
    std::vector<Material*> levelMats;
    Mesh* levelMesh = assets.load_obj_mesh(
        "city", (std::string(kAssetDir) + "city_edit.obj").c_str(), levelMats, kAssetDir);
    if (!levelMesh)
    {
        fprintf(stderr, "city.obj load failed \n");
        app.Destroy();
        return 1;
    }
    MeshInstance* level = scene.root().create_child<MeshInstance>("city");
    level->set_mesh(levelMesh);
    level->set_materials(levelMats);
    //level->set_scale(kModelScale);
    levelMesh->dump_surfaces("city"); // console: index/material_slot/bounds per surface
    // floor (surface 1, confirmed via L/P debug box) nudged up a hair —
    // closes the shadow peter-panning gap at wall/floor contacts with real
    // geometry overlap instead of shader/shadow-pass bias tuning
    levelMesh->transform_surface(0, Mat4::Translate(Vec3(0.f, 0.02f, 0.f)));

    // ── world collision: a plain triangle-soup CollisionSystem built
    // straight from the level mesh's own CPU-resident vertex/index data
    // (scene/Collision.hpp — Moller-Trumbore rayCast), same technique
    // demos/bsp/main.cpp uses for its BSP. Scaled by kModelScale up front
    // so every query after this is in plain world-space units, matching
    // playerPos/camera — no per-query rescaling. ──
    CollisionSystem worldCollision;
    {
        // city.obj's vertices are already world-scale (bspx_to_obj.py was
        // run with the 0.045 scale argument, and level->set_scale() below
        // is deliberately NOT called for the same reason) — this used to
        // multiply by kModelScale again for the old raw-scale city.h3d
        // pipeline; left in after that switch, it silently shrank the
        // WHOLE collision mesh to ~1/22nd size (a ~188-unit map collapsed
        // to ~±4 units around the origin), so any bullet raycast at real
        // world scale almost never intersected it — decals/sparks looked
        // "broken" because hits essentially never registered at all.
        const std::vector<MeshVertex>& verts = levelMesh->vertices();
        const std::vector<u32>& indices = levelMesh->indices();
        std::vector<Triangle> tris;
        tris.reserve(indices.size() / 3);
        for (size_t i = 0; i + 2 < indices.size(); i += 3)
            tris.emplace_back(verts[indices[i]].position, verts[indices[i + 1]].position,
                              verts[indices[i + 2]].position);
        worldCollision.addTriangles(tris);
        printf("world collision: %d triangles\n", worldCollision.triangleCount());
    }

    MorphMeshInstance* lower = load_part(&scene.root(), "lower", "lower.MD3", "lower_default.skin");
    if (!lower)
    {
        app.Destroy();
        return 1;
    }

    // formula derived from LEGS_WALK/LEGS_RUN 
    // eye: real_first = cfg_first - 71, real_count = cfg_count + 1 (i.e.
    // real_last = cfg_last - 70)  
 
    lower->add_clip("LEGS_IDLE", 187, 197, 15.f, true);
    lower->add_clip("LEGS_WALK", 100, 113, 15.f, true);
    lower->add_clip("LEGS_RUN", 117, 128, 20.f, true);
    lower->add_clip("LEGS_BACK", 129, 140, 15.f, true);
    lower->add_clip("LEGS_JUMP", 152, 158, 15.f, false);
    lower->add_clip("LEGS_LAND", 160, 171, 15.f, false);
    lower->add_clip("LEGS_TURN", 210, 217, 15.f, true);

 
    lower->add_clip("BOTH_DEATH1", 0, 27, 30.f, false);
    lower->add_clip("BOTH_DEAD1", 28, 28, 30.f, false);
    lower->add_clip("BOTH_DEATH2", 30, 57, 30.f, false);
    lower->add_clip("BOTH_DEAD2", 58, 58, 30.f, false);
    lower->add_clip("BOTH_DEATH3", 60, 88, 30.f, false);
    lower->add_clip("BOTH_DEAD3", 89, 89, 30.f, false);

     TagAttachment* torsoAttach = lower->create_child<TagAttachment>("torso_attach");
    if (!torsoAttach->attach(lower, "tag_torso"))
        fprintf(stderr, "lower.MD3 has no tag_torso\n");
    MorphMeshInstance* upper = load_part(torsoAttach, "upper", "upper.MD3", "upper_default.skin");

    upper->add_clip("TORSO_STAND", 159, 159, 30.f, true);
    upper->add_clip("TORSO_STAND2", 160, 160, 30.f, true);
    upper->add_clip("TORSO_ATTACK", 161, 161, 30.f, true);
    upper->add_clip("TORSO_ATTACK2", 162, 162, 30.f, true);
    upper->add_clip("TORSO_DROP", 163, 163, 30.f, true);
    upper->add_clip("TORSO_RAISE", 164, 164, 30.f, true);
    upper->add_clip("TORSO_GESTURE", 165, 165, 30.f, true);
 

    TagAttachment* headAttach = nullptr;
    MorphMeshInstance* head = nullptr;
    if (upper)
    {
        headAttach = upper->create_child<TagAttachment>("head_attach");
        if (!headAttach->attach(upper, "tag_head"))
            fprintf(stderr, "upper.MD3 has no tag_head\n");
        head = load_part(headAttach, "head", "head.MD3", "head_default.skin");
    }
    if (!upper || !head)
    {
        app.Destroy();
        return 1;
    }
 
    TagAttachment* weaponAttach = nullptr;
    BillboardNode* muzzleFlash = nullptr; // toggled visible briefly on fire 
    if (upper)
    {
        weaponAttach = upper->create_child<TagAttachment>("weapon_attach");
        if (!weaponAttach->attach(upper, "tag_weapon"))
            fprintf(stderr, "upper.MD3 has no tag_weapon\n");

        MorphKeyframes gunAnim;
        std::vector<Material*> gunMats;
        MorphTags gunTags;
        std::string gunPath = std::string(kGunDir) + "machinegun.md3";
        Mesh* gunMesh = assets.load_md3_mesh("machinegun", gunPath.c_str(), gunAnim, gunMats, &gunTags, kGunDir);
        if (gunMesh)
        {
  
            gl::Texture* gunTex = assets.loadTexture("machinegun_diffuse", (std::string(kGunDir) + "machinegun.jpg").c_str());
            for (Material* m : gunMats)
                if (m) m->diffuse = gunTex;

            MorphMeshInstance* weapon = weaponAttach->create_child<MorphMeshInstance>("weapon");
            weapon->set_anim_data(gunMesh, std::move(gunAnim), std::move(gunTags));
            weapon->set_materials(gunMats);

            TagAttachment* flashAttach = weapon->create_child<TagAttachment>("flash_attach");
            if (!flashAttach->attach(weapon, "tag_flash"))
                fprintf(stderr, "machinegun.md3 has no tag_flash\n");

            muzzleFlash = flashAttach->create_child<BillboardNode>("flash");
            muzzleFlash->texture =
                assets.loadTexture("machinegun_flash_diffuse", (std::string(kAssetDir) + "gfx/f_machinegun.jpg").c_str());
            muzzleFlash->blend = ParticleBlendMode::Additive;
            //muzzleFlash->depthTest = false; // additive muzzle flash must glow over the gun/geometry
            muzzleFlash->set_view_mode(BillboardViewMode::Free);
            muzzleFlash->set_size(2.35f, 2.35f);
            muzzleFlash->set_color(Vec4(1.f, 0.9f, 0.6f, 0.f));
        }
        else
            fprintf(stderr, "failed to load %s\n", gunPath.c_str());
    }

    lower->play("LEGS_TURN");
    upper->play("TORSO_STAND");

 
    const float kGroundY = 8.f * kModelScale;
    float feetOffset = -lower->get_mesh()->bounds().min.y * kModelScale;
    Vec3 playerPos(0.f, kGroundY + feetOffset, 0.f);
    float playerYaw = 0.f;
    float camYaw = 0.f; // eased toward playerYaw each frame — see the main loop
    lower->set_scale(kModelScale);
    printf("lower.MD3 bounds.min.y = %.3f raw -> feetOffset = %.3f world\n",
          lower->get_mesh()->bounds().min.y, feetOffset);

    const Quaternion kMeshForwardFix = Quaternion::FromAxisAngle(Vec3(0.f, 1.f, 0.f), 1.57079633f);

    // ── enemy patrol pathfinding: MicroPather (vendored, see
    // micropather.h/.cpp) A* over a walkability grid sampled from
    // worldCollision itself (CityGraph.hpp) — real level geometry, not
    // hand-guessed waypoint coordinates. Built once here (static geometry,
    // never changes at runtime), shared by every enemy's patrol logic in
    // the main loop below. ──
    CityGraph cityGraph;
    cityGraph.build(worldCollision, levelMesh->bounds(), 2.f, kGroundY + feetOffset + 0.9f);
    micropather::MicroPather pather(&cityGraph);
    printf("city graph: %d/%d cells walkable\n", cityGraph.walkableCount(), cityGraph.cellCount());
    {
        const BoundingBox& lb = levelMesh->bounds();
        printf("level bounds: (%.1f,%.1f,%.1f) - (%.1f,%.1f,%.1f)\n", lb.min.x, lb.min.y, lb.min.z,
              lb.max.x, lb.max.y, lb.max.z);
    }

    Camera3D* cam = scene.root().create_child<Camera3D>("cam");
    cam->set_perspective(60.f, 0.1f, 4000.f);
    float aimYaw = 0.f, aimPitch = 0.f;
    const float kAimYawLimit = 0.78539816f; // 45 degrees either side of playerYaw
    const float kAimPitchLimit = 0.35f; // ~20 degrees up/down

 
    Camera3D* worldCam = scene.root().create_child<Camera3D>("world");
    worldCam->set_perspective(70.f, 0.1f, 4000.f);
    worldCam->set_position(playerPos + Vec3(0.f, 2.f, 3.f));
    bool freeCam = false;
    int debugSurfaceIndex = -1; // L/P page through levelMesh's surfaces (see below)
    DebugFlyCam fly;
    fly.speed = 25.f; // city spans ~+-94 scaled units, walking speed is 3-6.5

 
    // bullet_mrk.PNG — a real RGBA asset with an actual alpha channel
    // (verified: alpha ranges 0-255, not flat), unlike hole_lg_mrk.jpg —
    // works correctly with Alpha blend, no procedural texture needed
    gl::Texture* decalTex = assets.loadTexture("bullet_decal", (std::string(kAssetDir) + "gfx/bullet_mrk.PNG").c_str());
    DecalSystemNode* decals = scene.root().create_child<DecalSystemNode>("decals", 192);
    decals->texture = decalTex;
    decals->blend = ParticleBlendMode::Alpha;

    ParticleSystemNode* sparks = scene.root().create_child<ParticleSystemNode>("sparks", 96);
    sparks->texture = assets.loadTexture("spark_glow", "assets/textures/light.jpg");
    sparks->blend = ParticleBlendMode::Additive;
 
    sparks->setContinuous(0.f)
        ->setShapeCone(35.f, 0.02f)
        ->setSpeed(1.f, 4.f)
        ->setLifetime(0.25f, 0.5f)
        ->setSize(Vec2(0.4f, 0.4f), Vec2(0.05f, 0.05f))
        ->setColor(Vec4(1.f, 0.9f, 0.5f, 1.f), Vec4(1.f, 0.3f, 0.05f, 0.f))
        ->setGravity(Vec3(0.f, -9.f, 0.f));

    // hit feedback: a distinct red burst for bullets landing on a person
    // (player or enemy) instead of the yellow spark used for wall/world
    // hits — same texture, different color/shape, so a hit reads instantly
    // as "person" vs "wall" without needing a HUD hit-marker
    ParticleSystemNode* hitFx = scene.root().create_child<ParticleSystemNode>("hitfx", 96);
    hitFx->texture = assets.loadTexture("spark_glow", "assets/textures/light.jpg");
    hitFx->blend = ParticleBlendMode::Additive;
    hitFx->setContinuous(0.f)
        ->setShapeCone(50.f, 0.03f)
        ->setSpeed(1.5f, 5.f)
        ->setLifetime(0.2f, 0.4f)
        ->setSize(Vec2(0.35f, 0.35f), Vec2(0.05f, 0.05f))
        ->setColor(Vec4(1.f, 0.15f, 0.1f, 1.f), Vec4(0.6f, 0.02f, 0.02f, 0.f))
        ->setGravity(Vec3(0.f, -6.f, 0.f));

 
    struct Bullet
    {
        Vec3 pos{0.f, 0.f, 0.f}, vel{0.f, 0.f, 0.f};
        float ttl = 0.f;
        bool active = false;
        MeshInstance* visual = nullptr;
    };
    const int kMaxBullets = 64; // bumped for more simultaneous shooters (see kEnemyCount below)
    const float kBulletSpeed = 60.f;
    const float kBulletLifetime = 2.f;
    std::vector<Bullet> bullets(kMaxBullets);
    Mesh* bulletMesh = assets.createSphere("bullet", 0.025f, 5, 6);
    Material* bulletMat = scene.create_material(1.f, 0.9f, 0.4f);
    bulletMat->unlit = true;
    for (Bullet& b : bullets)
    {
        b.visual = scene.root().create_child<MeshInstance>("bullet");
        b.visual->set_mesh(bulletMesh);
        b.visual->set_material(bulletMat);
        b.visual->visible = false;
    }
    int nextBullet = 0;
    float muzzleFlashTimer = 0.f;

    // ── enemy bullets: same pool pattern as the player's, own vector/tint
    // (red vs the player's yellow) so the two are visually distinguishable
    // and each pool's index cursor stays independent. ──
    std::vector<Bullet> enemyBullets(kMaxBullets);
    Material* enemyBulletMat = scene.create_material(1.f, 0.25f, 0.2f);
    enemyBulletMat->unlit = true;
    for (Bullet& b : enemyBullets)
    {
        b.visual = scene.root().create_child<MeshInstance>("enemy_bullet");
        b.visual->set_mesh(bulletMesh);
        b.visual->set_material(enemyBulletMat);
        b.visual->visible = false;
    }
    int nextEnemyBullet = 0;
    const float kPlayerBulletDamage = 25.f;  // 3 hits to kill kEnemyHealth (75)
    const float kEnemyBulletDamage = 10.f;   // 10 hits to kill 100 player health
    const float kEnemyEngageRange = 35.f;
    const float kEnemyStopRange = 10.f;
    const float kEnemyFireCooldown = 1.2f;
    const float kEnemyRespawnDelay = 6.f;

    // ── shared patrol route: every enemy walks the same loop of waypoints
    // (same idea as games/hoverjet's track.txt gates/Npc.hpp patrol
    // steering) instead of having its own private patrol — spread across
    // it (every other point) so they don't all clump on the same leg — and
    // walks it whenever it doesn't have LOS on the player.
    //
    // Loaded from kPatrolPath if a route was saved with the in-game editor
    // below (TAB free cam, N place a point where the crosshair-raycast
    // hits the level, BACKSPACE undo, DELETE clear, F5 save) — that's the
    // real, verified way to author this. Falls back to a handful of
    // hand-guessed points (snapped onto the nearest walkable cell so they
    // at least start valid) only until someone saves a real route. ──
    const char* kPatrolPath = "games/urbantactics/assets/patrol.txt";
    std::vector<Vec3> waypointList;
    if (!waypoints::load_route(kPatrolPath, waypointList))
    {
        // more points, spread further out toward the map's real ~±94 extent
        // (see "level bounds" printed above) — more life/coverage to stress
        // more of the level at once, not just the small patch near spawn
        waypointList = {
            Vec3(30.f, kGroundY + feetOffset, 30.f),   Vec3(0.f, kGroundY + feetOffset, 45.f),
            Vec3(-30.f, kGroundY + feetOffset, 30.f),  Vec3(-60.f, kGroundY + feetOffset, 0.f),
            Vec3(-20.f, kGroundY + feetOffset, -30.f), Vec3(0.f, kGroundY + feetOffset, -40.f),
            Vec3(20.f, kGroundY + feetOffset, -30.f),  Vec3(60.f, kGroundY + feetOffset, -10.f),
            Vec3(70.f, kGroundY + feetOffset, 40.f),   Vec3(-70.f, kGroundY + feetOffset, 60.f),
        };
        printf("waypoints: no saved route at '%s' — using %d built-in defaults\n", kPatrolPath,
              (int)waypointList.size());
    }
    // snap every point onto the graph's nearest walkable cell — hand-picked
    // or human-clicked, nobody's guaranteed the exact center of an open
    // cell, so trust the graph over the raw coordinate
    for (Vec3& wp : waypointList)
    {
        int cx, cz;
        if (cityGraph.nearestWalkable(wp, cx, cz))
        {
            Vec3 snapped = cityGraph.cellCenter(cx, cz);
            wp = Vec3(snapped.x, kGroundY + feetOffset, snapped.z);
        }
    }
    const float kWaypointTriggerRadius = 2.f;
    const float kEnemyPatrolSpeed = 1.6f; // slower than the 2.2 chase speed — a patrol, not a chase

    // more enemies = more simultaneous MorphMeshInstance/TagAttachment/
    // bullet/light/particle activity — deliberately stresses the engine
    // harder to surface exactly the kind of out-of-bounds/edge-case bug
    // this session already found once. Override with COREGL_ENEMY_COUNT.
    const int kEnemyCount = getenv("COREGL_ENEMY_COUNT") ? atoi(getenv("COREGL_ENEMY_COUNT")) : 8;
    std::vector<Enemy> enemies;
    enemies.reserve((size_t)kEnemyCount);
    for (int i = 0; i < kEnemyCount; ++i)
    {
        int startWaypoint = waypointList.empty() ? 0 : (i * 2) % (int)waypointList.size();
        Vec3 spawnPos = waypointList.empty() ? Vec3(0.f, kGroundY + feetOffset, 0.f)
                                             : waypointList[(size_t)startWaypoint];
        Enemy e = spawn_enemy(assets, scene, i, spawnPos, kModelScale);
        if (!waypointList.empty())
            e.patrolTarget = (startWaypoint + 1) % (int)waypointList.size(); // heads for the NEXT point first
        enemies.push_back(e);
    }

    float playerHealth = 100.f;
    float survivalTime = 0.f;
    int killCount = 0;
    bool gameOver = false;
    // screen-space "you got hit" feedback: a full-screen red flash that
    // fades out over kPlayerHitFlashDuration, drawn in the HUD block below
    const float kPlayerHitFlashDuration = 0.25f;
    float playerHitFlashTimer = 0.f;

    // ── in-game patrol waypoint editor — same idea as games/hoverjet's
    // track editor (TAB free cam, N place, BACKSPACE undo, DELETE clear,
    // F5 save), simplified (no per-point facing/gate mesh, just plain
    // markers): walk the level in free cam, place points where the
    // crosshair-raycast hits real geometry, save them to kPatrolPath. This
    // is the actual authoritative way to build a route now — the built-in
    // 6-point fallback above only exists for a first run before anyone's
    // saved one. Seeded from whatever load_route/the fallback produced
    // above, so F5 without placing anything just re-snaps+re-saves the
    // current route. ──
    std::vector<Vec3> editWaypoints = waypointList;
    std::vector<MeshInstance*> editMarkers;
    Mesh* waypointMarkerMesh = assets.createSphere("waypoint_marker", 0.4f, 6, 8);
    Material* waypointMarkerMat = scene.create_material(0.2f, 1.f, 0.9f);
    waypointMarkerMat->unlit = true;
    auto spawnWaypointMarker = [&](const Vec3& pos) {
        MeshInstance* marker = scene.root().create_child<MeshInstance>("waypoint_marker");
        marker->set_mesh(waypointMarkerMesh);
        marker->set_material(waypointMarkerMat);
        marker->set_position(pos);
        editMarkers.push_back(marker);
    };
    for (const Vec3& wp : editWaypoints) spawnWaypointMarker(wp);
    bool haveCursorHit = false;
    Vec3 cursorHit(0.f, 0.f, 0.f);
    // any edit invalidates in-flight enemy routes/indices against the (now
    // different-length) list — reset them to start clean off the new route
    // rather than risk an out-of-range patrolTarget or a stale path
    auto resyncEnemyPatrols = [&]() {
        waypointList = editWaypoints;
        int count = (int)waypointList.size();
        for (Enemy& e : enemies)
        {
            e.path.clear();
            e.pathIndex = 0;
            e.patrolTarget = count > 0 ? (e.patrolTarget % count) : 0;
        }
    };

    // ── crosshair: reticle projected from the actual bullet aim point in
    // world space, so the on-screen reticle always marks where the bullet
    // will go. The aim point is computed from the camera's forward vector
    // plus the aim offsets; the bullet is fired from the weapon to that
    // same aim point, so the crosshair and trajectory never diverge. ──
    gl::Batch hud;
    hud.Init();
    gl::Texture* crosshairTex = assets.loadTexture("crosshair", (std::string(kAssetDir) + "gfx/crosshaira.tga").c_str());
    const float kCrosshairSize = 24.f;
    const int kVirtualW = 1280, kVirtualH = 720; // matches render_fit's virtual resolution below
    const float kAimDistance = 50.f;            // world distance at which the bullet and camera ray meet
    bool firePending = false;

    scene.set_active_camera(cam);
    scene.ready();

    gl::u64 lastTicks = SDL_GetPerformanceCounter();
    const gl::u64 freq = SDL_GetPerformanceFrequency();

    int frame = 0;
    bool running = true;
    while (running)
    {
        SDL_Event ev;
        while (SDL_PollEvent(&ev))
        {
            if (ev.type == SDL_QUIT) running = false;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE) running = false;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_F10)
            {
                int gw, gh;
                app.DrawableSize(&gw, &gh);
                app.gif.Toggle(gw, gh);
            }
            // restart after death: reset player + survival stats and
            // force-respawn every enemy immediately, regardless of their
            // individual respawnTimer
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_R && gameOver)
            {
                playerHealth = 100.f;
                survivalTime = 0.f;
                killCount = 0;
                gameOver = false;
                playerHitFlashTimer = 0.f;
                playerPos = Vec3(0.f, kGroundY + feetOffset, 0.f);
                playerYaw = 0.f;
                for (Enemy& e : enemies)
                {
                    e.health = kEnemyHealth;
                    e.alive = true;
                    e.respawnTimer = 0.f;
                    e.fireCooldown = 0.f;
                    e.pos = e.spawnPos;
                    if (e.lower) e.lower->set_position(e.pos);
                    if (e.marker)
                    {
                        e.marker->set_position(e.pos + Vec3(0.f, 1.6f, 0.f));
                        e.marker->intensity = 1.2f; // PointLight has no visible flag — 0 intensity is "off"
                    }
                }
                printf("restarted\n");
            }
            // fire: left mouse click queues one bullet. The actual fire direction
            // is resolved later in the frame using the then-current camera
            // (crosshair aim point for the gameplay cam, worldCam forward for
            // free-fly).
            if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT && weaponAttach)
            {
                firePending = true;
            }
            // always-on aim look (no click-hold) — clamped to a narrow cone
            // around playerYaw, not a free-look camera; see kAimYawLimit/
            // kAimPitchLimit above
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_TAB)
            {
                freeCam = !freeCam;
                scene.set_active_camera(freeCam ? worldCam : cam);
                printf("free cam: %s\n", freeCam ? "on" : "off");
            }
            // debug: L/P page which ONE surface of the level mesh gets a
            // wireframe box (dump_surfaces() at startup already printed
            // every index/bounds; this just confirms which index is which
            // piece on screen before any raycast-based picking exists)
            if (ev.type == SDL_KEYDOWN && (ev.key.keysym.scancode == SDL_SCANCODE_L ||
                                           ev.key.keysym.scancode == SDL_SCANCODE_P))
            {
                int count = (int)levelMesh->surfaces().size();
                if (count > 0)
                {
                    int step = (ev.key.keysym.scancode == SDL_SCANCODE_L) ? 1 : -1;
                    debugSurfaceIndex = ((debugSurfaceIndex + step) % count + count) % count;
                    renderer.set_debug_surface_index(level, debugSurfaceIndex);
                    const Surface& s = levelMesh->surfaces()[(size_t)debugSurfaceIndex];
                    printf("surface debug box: [%d] bounds=(%.2f,%.2f,%.2f)-(%.2f,%.2f,%.2f)\n",
                          debugSurfaceIndex, s.bounds.min.x, s.bounds.min.y, s.bounds.min.z,
                          s.bounds.max.x, s.bounds.max.y, s.bounds.max.z);
                }
            }
            if (!freeCam && ev.type == SDL_MOUSEMOTION)
            {
                aimYaw -= (float)ev.motion.xrel * 0.004f;
                aimPitch -= (float)ev.motion.yrel * 0.004f;
                if (aimYaw > kAimYawLimit) aimYaw = kAimYawLimit;
                if (aimYaw < -kAimYawLimit) aimYaw = -kAimYawLimit;
                if (aimPitch > kAimPitchLimit) aimPitch = kAimPitchLimit;
                if (aimPitch < -kAimPitchLimit) aimPitch = -kAimPitchLimit;
            }
            // ── patrol waypoint editor (free cam only) — same keys as
            // games/hoverjet's track editor: N place a point at the
            // crosshair raycast hit, BACKSPACE undo, DELETE clear all, F5
            // save to kPatrolPath. See cursorHit/haveCursorHit's per-frame
            // update below (mouse-pick against worldCollision). ──
            if (freeCam && ev.type == SDL_KEYDOWN)
            {
                if (ev.key.keysym.scancode == SDL_SCANCODE_N && haveCursorHit)
                {
                    editWaypoints.push_back(cursorHit);
                    spawnWaypointMarker(cursorHit);
                    resyncEnemyPatrols();
                    printf("waypoint editor: placed #%d (%d total)\n", (int)editWaypoints.size(),
                          (int)editWaypoints.size());
                }
                else if (ev.key.keysym.scancode == SDL_SCANCODE_BACKSPACE && !editWaypoints.empty())
                {
                    editWaypoints.pop_back();
                    editMarkers.back()->visible = false; // leaked, not worth a real removal API for a demo tool
                    editMarkers.pop_back();
                    resyncEnemyPatrols();
                    printf("waypoint editor: undo (%d left)\n", (int)editWaypoints.size());
                }
                else if (ev.key.keysym.scancode == SDL_SCANCODE_DELETE)
                {
                    for (MeshInstance* m : editMarkers) m->visible = false; // leaked, see BACKSPACE above
                    editMarkers.clear();
                    editWaypoints.clear();
                    resyncEnemyPatrols();
                    printf("waypoint editor: cleared all\n");
                }
                else if (ev.key.keysym.scancode == SDL_SCANCODE_F5)
                {
                    bool ok = waypoints::save_route(kPatrolPath, editWaypoints);
                    printf("waypoint editor: %s %d point(s) to %s\n", ok ? "saved" : "FAILED to save",
                          (int)editWaypoints.size(), kPatrolPath);
                }
            }
            fly.handle(ev); // only updates yaw/pitch/looking state; harmless outside free-cam mode
           
           
        }
        if (!running) break;

        gl::u64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - lastTicks) / (double)freq);
        lastTicks = now;
        if (dt > 0.1f) dt = 0.1f;

        int windowW, windowH;
        app.DrawableSize(&windowW, &windowH);

        if (!gameOver) survivalTime += dt;
        if (playerHitFlashTimer > 0.f) playerHitFlashTimer -= dt;

        bool isMoving = false;
        bool isTurning = false;
        bool run = false;
        if (!gameOver)
        {
            const Uint8* keys = SDL_GetKeyboardState(nullptr);
            const float kTurnRate = 2.2f; // rad/s
            if (keys[SDL_SCANCODE_D]) { playerYaw += kTurnRate * dt; isTurning = true; }
            if (keys[SDL_SCANCODE_A]) { playerYaw -= kTurnRate * dt; isTurning = true; }

            Vec3 fwd(sinf(playerYaw), 0.f, -cosf(playerYaw));
            run = keys[SDL_SCANCODE_LSHIFT] != 0;
            if (keys[SDL_SCANCODE_W])
            {
                playerPos += fwd * ((run ? 6.5f : 3.f) * dt);
                isMoving = true;
            }
            if (keys[SDL_SCANCODE_S])
            {
                playerPos -= fwd * ((run ? 6.5f : 3.f) * dt);
                isMoving = true;
            }
        }
        // footstep loop: start/stop run.wav on isMoving's edge, not
        // re-triggered every frame while held — playSfxLoop mirrors
        // hoverjet's engine-hum pattern (audio.hpp's own comment on why a
        // looping SFX, not music, here)
        if (audioReady && bootSnd)
        {
            if (isMoving && !wasMoving)
                runVoice = audioEngine.playSfxLoop(bootSnd, 0.5f, run ? 1.3f : 1.f);
            else if (!isMoving && wasMoving)
                audioEngine.stop(runVoice);
        }
        wasMoving = isMoving;

        lower->set_position(playerPos);
        lower->set_rotation(Quaternion::FromAxisAngle(Vec3(0.f, 1.f, 0.f), -playerYaw) * kMeshForwardFix);
        const char* legsClip = isMoving ? (run ? "LEGS_RUN" : "LEGS_WALK")
                              : isTurning ? "LEGS_TURN"
                                          : "LEGS_IDLE";
        lower->play(legsClip);

        // ── enemy AI: decide movement/facing/animation/fire-intent now (same
        // "decide before scene.update, resolve fire after" shape the player
        // uses above for its own weapon) — see spawn_enemy's doc comment for
        // why this stays engine-primitive-only (CollisionSystem::rayCast for
        // line-of-sight, straight-line chase, no navmesh). ──
        std::vector<bool> enemyWantsFire(enemies.size(), false);
        // wall check for enemy movement (chase + patrol, below): a short
        // chest-height raycast along the intended step, same worldCollision
        // the bullets/LOS check already use. Straight-line chase/patrol
        // with no collision at all let enemies walk straight through
        // building walls — this doesn't route them AROUND an obstacle (no
        // navmesh, see spawn_enemy's doc comment), it just stops them from
        // ever stepping through solid geometry; they stand at the wall
        // until the target (player or waypoint) changes.
        auto blockedAhead = [&](const Vec3& from, const Vec3& dir, float stepDist) -> bool {
            if (stepDist < 1e-4f) return false;
            Ray ray(from + Vec3(0.f, 0.9f, 0.f), dir);
            CollisionInfo hit;
            return worldCollision.rayCast(ray, stepDist + 0.3f, hit); // small lookahead margin
        };
        if (!gameOver)
        {
            for (size_t i = 0; i < enemies.size(); ++i)
            {
                Enemy& e = enemies[i];
                if (e.fireCooldown > 0.f) e.fireCooldown -= dt;
                if (e.muzzleFlashTimer > 0.f)
                {
                    e.muzzleFlashTimer -= dt;
                    if (e.muzzleFlashTimer <= 0.f && e.muzzleFlash)
                        e.muzzleFlash->set_color(Vec4(1.f, 0.9f, 0.6f, 0.f));
                }

                if (!e.alive)
                {
                    e.respawnTimer -= dt;
                    if (e.respawnTimer <= 0.f)
                    {
                        e.alive = true;
                        e.health = kEnemyHealth;
                        e.pos = e.spawnPos;
                        if (e.lower)
                        {
                            e.lower->set_position(e.pos);
                            e.lower->play("LEGS_IDLE");
                        }
                        if (e.upper) e.upper->play("TORSO_STAND");
                        if (e.marker) e.marker->intensity = 1.2f;
                    }
                    continue;
                }

                Vec3 toPlayer = playerPos - e.pos;
                toPlayer.y = 0.f; // ground-plane only — the rig turns/walks flat, doesn't aim up/down
                float dist = toPlayer.length();
                bool hasLOS = false;
                if (dist > 1e-3f && dist < kEnemyEngageRange)
                {
                    Vec3 eyePos = e.pos + Vec3(0.f, 1.5f, 0.f);
                    Vec3 playerEye = playerPos + Vec3(0.f, 1.f, 0.f);
                    Vec3 rayDir = playerEye - eyePos;
                    float rayLen = rayDir.length();
                    if (rayLen > 1e-3f)
                    {
                        Ray ray(eyePos, rayDir * (1.f / rayLen));
                        CollisionInfo hit;
                        hasLOS = !worldCollision.rayCast(ray, rayLen, hit);
                    }
                }

                const char* enemyLegsClip = "LEGS_IDLE";
                const char* enemyTorsoClip = "TORSO_STAND";
                if (hasLOS)
                {
                    float yaw = atan2f(toPlayer.x, -toPlayer.z);
                    e.yaw = yaw;
                    if (e.lower)
                        e.lower->set_rotation(Quaternion::FromAxisAngle(Vec3(0.f, 1.f, 0.f), -yaw) *
                                              kMeshForwardFix);

                    if (dist > kEnemyStopRange)
                    {
                        Vec3 dir = toPlayer * (1.f / dist);
                        float step = 2.2f * dt; // enemy walk speed
                        if (!blockedAhead(e.pos, dir, step)) e.pos += dir * step;
                        enemyLegsClip = "LEGS_WALK";
                    }

                    if (e.fireCooldown <= 0.f)
                    {
                        enemyWantsFire[i] = true;
                        e.fireCooldown = kEnemyFireCooldown;
                        enemyTorsoClip = "TORSO_ATTACK";
                    }
                }
                else if (!waypointList.empty())
                {
                    // patrol: follow an A* route to
                    // waypointList[patrolTarget] (CityGraph.hpp/MicroPather)
                    // instead of a straight line — same
                    // reached-check/advance/loop shape as hoverjet's
                    // Npc::update (Npc.hpp), just against the current PATH
                    // NODE instead of the raw waypoint, and steering by
                    // directly facing+moving instead of that game's
                    // turn-input model.
                    int waypointCount = (int)waypointList.size();
                    if (e.path.empty() || e.pathIndex >= e.path.size())
                    {
                        std::vector<Vec3> newPath;
                        if (find_path(pather, cityGraph, e.pos, waypointList[(size_t)e.patrolTarget],
                                      newPath) &&
                            !newPath.empty())
                        {
                            e.path = std::move(newPath);
                            e.pathIndex = 0;
                        }
                        else
                        {
                            // unreachable (or already there) — try the next
                            // leg next frame rather than get stuck forever
                            e.patrolTarget = (e.patrolTarget + 1) % waypointCount;
                        }
                    }

                    if (!e.path.empty() && e.pathIndex < e.path.size())
                    {
                        Vec3 toNode = e.path[e.pathIndex] - e.pos;
                        toNode.y = 0.f;
                        float nodeDist = toNode.length();
                        if (nodeDist < kWaypointTriggerRadius)
                        {
                            ++e.pathIndex;
                            if (e.pathIndex >= e.path.size())
                                e.patrolTarget = (e.patrolTarget + 1) % waypointCount; // route finished
                        }
                        else if (nodeDist > 1e-3f)
                        {
                            Vec3 dir = toNode * (1.f / nodeDist);
                            float step = kEnemyPatrolSpeed * dt;
                            // the path only ever crosses graph-connected
                            // (walkable) cells, so this should essentially
                            // never trip — kept as a cheap last-resort stop
                            if (!blockedAhead(e.pos, dir, step)) e.pos += dir * step;
                            float yaw = atan2f(dir.x, -dir.z);
                            e.yaw = yaw;
                            if (e.lower)
                                e.lower->set_rotation(
                                    Quaternion::FromAxisAngle(Vec3(0.f, 1.f, 0.f), -yaw) * kMeshForwardFix);
                            enemyLegsClip = "LEGS_WALK";
                        }
                    }
                }

                if (e.lower)
                {
                    e.lower->set_position(e.pos);
                    e.lower->play(enemyLegsClip);
                }
                if (e.upper) e.upper->play(enemyTorsoClip);
                if (e.marker) e.marker->set_position(e.pos + Vec3(0.f, 1.6f, 0.f));
            }
        }

        scene.update(dt); // also advances torso_attach/head_attach (TagAttachment::_update)

        if (muzzleFlashTimer > 0.f)
        {
            muzzleFlashTimer -= dt;
            if (muzzleFlashTimer <= 0.f && muzzleFlash)
                muzzleFlash->set_color(Vec4(1.f, 0.9f, 0.6f, 0.f));
        }

        // resolve enemy fire intents queued above, now that scene.update()
        // has refreshed each weaponAttach's global position — same
        // decide-then-resolve-after-update shape as the player's firePending
        for (size_t i = 0; i < enemies.size(); ++i)
        {
            if (!enemyWantsFire[i]) continue;
            Enemy& e = enemies[i];
            if (!e.weaponAttach) continue;
            Vec3 firePos = e.weaponAttach->get_global_position();
            Vec3 dir = (playerPos + Vec3(0.f, 1.f, 0.f)) - firePos;
            float len = dir.length();
            if (len < 1e-3f) continue;
            dir = dir * (1.f / len);
            const float kSpread = 0.05f; // a few degrees of inaccuracy, so the player can dodge
            dir.x += ((rand() % 1000) / 1000.f - 0.5f) * kSpread;
            dir.y += ((rand() % 1000) / 1000.f - 0.5f) * kSpread;
            dir.z += ((rand() % 1000) / 1000.f - 0.5f) * kSpread;
            dir = dir.normalized();

            Bullet& b = enemyBullets[nextEnemyBullet];
            nextEnemyBullet = (nextEnemyBullet + 1) % kMaxBullets;
            b.pos = firePos;
            b.vel = dir * kBulletSpeed;
            b.ttl = kBulletLifetime;
            b.active = true;
            b.visual->set_position(b.pos);
            b.visual->visible = true;
            if (e.muzzleFlash)
            {
                e.muzzleFlash->set_color(Vec4(1.f, 0.9f, 0.6f, 1.f));
                e.muzzleFlashTimer = 0.06f;
            }
            if (audioReady && shotSnd)
                audioEngine.playSfx(shotSnd, 0.6f, 0.8f); // quieter/lower-pitched than the player's own shot
        }

        // bullet pool: move each active bullet, raycast the segment it
        // just swept against the level's triangle soup (worldCollision) —
        // a per-frame short raycast, not one long cast at fire time, so a
        // slow-enough bullet can't tunnel through a thin wall between
        // frames. Hit -> decal + spark burst, deactivate. Otherwise ages
        // out via ttl. Also tests against alive enemies (skipped if it
        // already hit a wall this frame — a wall hit takes priority and
        // stops the bullet there) — see segment_hits_person/kEnemyHitZones/kPlayerBulletDamage.
        for (Bullet& b : bullets)
        {
            if (!b.active) continue;
            b.ttl -= dt;
            Vec3 newPos = b.pos + b.vel * dt;
            Vec3 seg = newPos - b.pos;
            float segLen = seg.length();
            bool hitSomething = false;
            if (segLen > 1e-4f)
            {
                Ray ray(b.pos, seg * (1.f / segLen));
                CollisionInfo hit;
                if (worldCollision.rayCast(ray, segLen, hit))
                {
                    emit_bullet_impact(decals, sparks, hit.point, hit.normal);
                    hitSomething = true;
                }
            }
            if (!hitSomething)
            {
                for (Enemy& e : enemies)
                {
                    if (!e.alive) continue;
                    Vec3 impact;
                    if (!segment_hits_person(b.pos, newPos, e.pos, impact)) continue;

                    e.health -= kPlayerBulletDamage;
                    emit_hit_feedback(hitFx, impact);
                    hitSomething = true;
                    if (e.health <= 0.f)
                    {
                        e.alive = false;
                        e.respawnTimer = kEnemyRespawnDelay;
                        if (e.lower) e.lower->play("BOTH_DEATH1");
                        if (e.marker) e.marker->intensity = 0.f; // PointLight has no visible flag
                        if (audioReady && killSnd) audioEngine.playSfx(killSnd, 0.8f);
                        ++killCount;
                    }
                    break;
                }
            }
            if (hitSomething || b.ttl <= 0.f)
            {
                b.active = false;
                b.visual->visible = false;
                continue;
            }
            b.pos = newPos;
            b.visual->set_position(b.pos);
        }

        // enemy bullets: identical shape, hits the player instead of enemies
        for (Bullet& b : enemyBullets)
        {
            if (!b.active) continue;
            b.ttl -= dt;
            Vec3 newPos = b.pos + b.vel * dt;
            Vec3 seg = newPos - b.pos;
            float segLen = seg.length();
            bool hitSomething = false;
            if (segLen > 1e-4f)
            {
                Ray ray(b.pos, seg * (1.f / segLen));
                CollisionInfo hit;
                if (worldCollision.rayCast(ray, segLen, hit))
                {
                    emit_bullet_impact(decals, sparks, hit.point, hit.normal);
                    hitSomething = true;
                }
            }
            if (!hitSomething && !gameOver)
            {
                Vec3 impact;
                if (segment_hits_person(b.pos, newPos, playerPos, impact))
                {
                    playerHealth -= kEnemyBulletDamage;
                    emit_hit_feedback(hitFx, impact);
                    playerHitFlashTimer = kPlayerHitFlashDuration;
                    if (playerHealth <= 0.f)
                    {
                        playerHealth = 0.f;
                        gameOver = true;
                    }
                    hitSomething = true;
                }
            }
            if (hitSomething || b.ttl <= 0.f)
            {
                b.active = false;
                b.visual->visible = false;
                continue;
            }
            b.pos = newPos;
            b.visual->set_position(b.pos);
        }

        if (!freeCam)
        {
            upper->set_rotation(Quaternion::FromAxisAngle(Vec3(0.f, 1.f, 0.f), aimYaw));

 
            camYaw += (playerYaw - camYaw) * (1.f - expf(-8.f * dt));

            Vec3 backDir(sinf(camYaw), 0.f, -cosf(camYaw));
            const float camDist = 2.2f, camHeight = 2.55f, shoulderOffset = 0.5f;
            Vec3 eye = playerPos + Vec3(0.f, camHeight, 0.f);
            Vec3 rightVec(cosf(camYaw), 0.f, sinf(camYaw));
            cam->set_position(eye - backDir * camDist + rightVec * shoulderOffset);
            Vec3 lookDir(sinf(camYaw) * cosf(aimPitch), sinf(aimPitch), -cosf(camYaw) * cosf(aimPitch));
            cam->look_at(eye + lookDir * 10.f);
        }
        else
        {
            fly.apply(worldCam, dt);

            // waypoint editor: raycast from the mouse cursor against
            // worldCollision (same idea as games/hoverjet's editor, which
            // raycasts against its terrain heightmap instead — this level
            // is a triangle soup, so CollisionSystem::rayCast is the
            // equivalent). Window pixels -> pixels within the letterboxed
            // content rect, same conversion render_fit's own viewport uses.
            ViewportRect vp = compute_viewport_fit(windowW, windowH, kVirtualW, kVirtualH, ViewportFitMode::Letterbox);
            int mx, my;
            SDL_GetMouseState(&mx, &my);
            float localX = (float)(mx - vp.x), localY = (float)(my - vp.y);
            Vec3 rayDir = worldCam->screen_to_ray(localX, localY, vp.w, vp.h);
            Ray pickRay(worldCam->get_global_position(), rayDir);
            CollisionInfo pickHit;
            haveCursorHit = worldCollision.rayCast(pickRay, 500.f, pickHit);
            if (haveCursorHit) cursorHit = pickHit.point;
        }

        // Compute the shared aim point and its screen projection after the
        // camera is positioned, so the crosshair and any fired bullet use
        // the same world-space target.
        Vec3 aimPoint;
        float crosshairX = 0.f, crosshairY = 0.f;
        bool crosshairVisible = false;
        if (!freeCam && weaponAttach)
        {
            Vec3 camPos = cam->get_global_position();
            Vec3 camForward = cam->global_forward();
            Vec3 aimDir = Quaternion::FromAxisAngle(Vec3(0.f, 1.f, 0.f), aimYaw).rotateVector(camForward);
            aimPoint = camPos + aimDir * kAimDistance;
            crosshairVisible = cam->world_to_screen(aimPoint, kVirtualW, kVirtualH, crosshairX, crosshairY);
        }

        if (gameOver) firePending = false; // drop any queued shot rather than fire it on restart
        if (firePending && weaponAttach)
        {
            Vec3 fireDir;
            if (freeCam)
            {
                fireDir = worldCam->forward();
            }
            else
            {
                Vec3 weaponPos = weaponAttach->get_global_position();
                fireDir = (aimPoint - weaponPos).normalized();
            }
            Bullet& b = bullets[nextBullet];
            nextBullet = (nextBullet + 1) % kMaxBullets;
            b.pos = weaponAttach->get_global_position();
            b.vel = fireDir * kBulletSpeed;
            b.ttl = kBulletLifetime;
            b.active = true;
            b.visual->set_position(b.pos);
            b.visual->visible = true;

            if (muzzleFlash)
            {
                muzzleFlash->set_color(Vec4(1.f, 0.9f, 0.6f, 1.f));
                muzzleFlashTimer = 0.06f;
            }
            if (audioReady && shotSnd)
                audioEngine.playSfx(shotSnd, 0.9f, 0.95f + (float)rand() / (float)RAND_MAX * 0.1f);
            firePending = false;
        }

        renderer.render_fit(scene, windowW, windowH, kVirtualW, kVirtualH, ViewportFitMode::Letterbox);

        if (!freeCam && crosshairTex && crosshairVisible)
        {
            Mat4 ortho = Mat4::Ortho(0.f, (float)kVirtualW, (float)kVirtualH, 0.f, -1.f, 1.f);
            hud.SetProjection(ortho.x);
            gl::Renderer::SetDepthTest(false);
            gl::Renderer::SetBlend(true);
            gl::Renderer::SetBlendFactors(gl::BlendFactor::SRC_ALPHA, gl::BlendFactor::ONE_MINUS_SRC_ALPHA);
            hud.SetColor(255, 255, 255, 230);
            hud.Quad(*crosshairTex, crosshairX - kCrosshairSize * 0.5f, crosshairY - kCrosshairSize * 0.5f, kCrosshairSize,
                    kCrosshairSize, true, false);
            hud.Render();
            gl::Renderer::SetBlend(false);
            gl::Renderer::SetDepthTest(true);
        }

        // ── survival HUD: health/timer/kills panel + game-over screen, same
        // panel+text pattern as games/hoverjet/src/main.cpp's speed/altitude
        // HUD (gl::Batch::Rect + Text/TextWidth) — always on, unlike the
        // crosshair above which only makes sense in the gameplay camera. ──
        {
            Mat4 ortho = Mat4::Ortho(0.f, (float)kVirtualW, (float)kVirtualH, 0.f, -1.f, 1.f);
            hud.SetProjection(ortho.x);
            gl::Renderer::SetDepthTest(false);
            gl::Renderer::SetBlend(true);
            gl::Renderer::SetBlendFactors(gl::BlendFactor::SRC_ALPHA, gl::BlendFactor::ONE_MINUS_SRC_ALPHA);

            // "you got hit" flash: full-screen red rect, fading out over
            // kPlayerHitFlashDuration — drawn first so the health/timer
            // panel text stays readable on top of it
            if (playerHitFlashTimer > 0.f)
            {
                gl::u8 flashAlpha = (gl::u8)(120.f * (playerHitFlashTimer / kPlayerHitFlashDuration));
                hud.SetColor(200, 20, 20, flashAlpha);
                hud.Rect(0.f, 0.f, (float)kVirtualW, (float)kVirtualH);
            }

            char healthLine[32], timerLine[32], killLine[32];
            snprintf(healthLine, sizeof(healthLine), "health %3.0f", playerHealth > 0.f ? playerHealth : 0.f);
            snprintf(timerLine, sizeof(timerLine), "time   %5.1fs", survivalTime);
            snprintf(killLine, sizeof(killLine), "kills  %d", killCount);

            hud.SetColor(10, 14, 20, 190);
            hud.Rect(10.f, 10.f, 180.f, 76.f);
            hud.SetColor(255, 120, 120, 255);
            hud.Text(20.f, 18.f, 16.f, healthLine);
            hud.SetColor(150, 230, 255, 255);
            hud.Text(20.f, 38.f, 16.f, timerLine);
            hud.SetColor(255, 220, 120, 255);
            hud.Text(20.f, 58.f, 16.f, killLine);

            if (gameOver)
            {
                const char* title = "GAME OVER";
                char stats[64];
                snprintf(stats, sizeof(stats), "survived %.1fs | %d kills", survivalTime, killCount);
                const char* prompt = "press R to restart";

                float titleSize = 56.f, statsSize = 20.f, promptSize = 16.f;
                float tw = hud.TextWidth(titleSize, title);
                hud.SetColor(255, 80, 80, 255);
                hud.Text((float)kVirtualW * 0.5f - tw * 0.5f, (float)kVirtualH * 0.35f, titleSize, title);

                tw = hud.TextWidth(statsSize, stats);
                hud.SetColor(255, 255, 255, 255);
                hud.Text((float)kVirtualW * 0.5f - tw * 0.5f, (float)kVirtualH * 0.35f + titleSize + 10.f,
                         statsSize, stats);

                tw = hud.TextWidth(promptSize, prompt);
                hud.SetColor(200, 200, 200, 255);
                hud.Text((float)kVirtualW * 0.5f - tw * 0.5f, (float)kVirtualH * 0.35f + titleSize + 40.f,
                         promptSize, prompt);
            }

            hud.Render();
            gl::Renderer::SetBlend(false);
            gl::Renderer::SetDepthTest(true);
        }

        if (audioReady) audioEngine.update();

        if (getenv("COREGL_AI_DIAG") && frame % 60 == 0 && !enemies.empty())
        {
            const Enemy& e0 = enemies[0];
            printf("DEBUG enemy0: pos(%.1f,%.1f) alive=%d target=%d path=%zu/%zu\n", e0.pos.x, e0.pos.z,
                  e0.alive, e0.patrolTarget, e0.pathIndex, e0.path.size());
        }

        app.EndFrame();

        ++frame;
        if (maxFrames > 0 && frame >= maxFrames) running = false;
    }

    if (getenv("COREGL_GIF_AUTOSTART")) app.gif.Toggle(0, 0);
    printf("frames: %d\n", frame);
    if (audioReady) audioEngine.shutdown();
    hud.Release();
    scene.release_gpu();
    assets.release();
    renderer.release();
    app.Destroy();
    return 0;
}
