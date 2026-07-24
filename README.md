# razor3d

A node-based, C++11 3D game engine — scene graph, mesh/material system,
skeletal and morph animation, multi-format mesh loading, procedural geometry,
VFX nodes, five terrain variants, CSG/volume meshing, behavior controllers,
BSP levels, and A\* pathfinding, on top of a hand-written OpenGL render
backend. No exceptions, no smart pointers — raw pointers with explicit
lifetime, plain-data structs, C-style APIs throughout.

```cpp
#include <scene/Scene.hpp>
#include <scene/SceneRenderer.hpp>
#include <scene/Node3D.hpp>
#include <scene/Mesh.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/Material.hpp>
#include <scene/AssetManager.hpp>

Scene         scene;
SceneRenderer renderer;
renderer.init();

// Primitives come from the AssetManager singleton, which owns the Mesh
// memory and uploads it — don't call primitives:: directly.
AssetManager& assets = AssetManager::instance();
Mesh* cube_mesh = assets.createCube("cube", 1.f, 1.f, 1.f);

Material* mat = scene.create_material();
mat->base_color = {0.8f, 0.4f, 0.2f};

MeshInstance* node = scene.root().create_child<MeshInstance>();
node->set_mesh(cube_mesh);
node->set_material(mat);
node->set_position({0.f, 0.f, -5.f});

scene.ready();
while (running)
{
    scene.update(dt);
    renderer.render(scene, windowW, windowH);
}
```

## Layout

- **`core/`** — the OpenGL render backend, [glcore](https://github.com/akadjoker/coregl) as a git submodule. State-cached `Renderer`, `Shader`, `Buffer`/`VertexArray`, `Texture`/`FrameBuffer`, hardware `Query`, and the immediate-mode `Batch` renderer (2D/3D shapes, text). Zero dependency on anything above it.
- **`scene/`** — the actual engine: `Scene`/`Node` graph, `Mesh`/`Material`/`MeshInstance`, skeletal (`SkinnedMesh`) and MD3-style morph animation, terrain (heightmap/paged/infinite/tiled/LOD), particles/decals/ribbon trails/lens flares, CSG and volumetric meshing, `Behavior` controllers, BSP level loading + collision, `CollisionSystem` (triangle-soup raycast/sphere-slide), and the multi-root virtual filesystem every asset loader reads through.
- **`demos/`** — one focused demo per feature (terrain variants, water/ocean, particles, BSP, glTF/MD3/3DS/MS3D import, CSG, volume meshing, PBR, ...).
- **`games/`** — full playable examples built entirely from engine primitives: `hoverjet` (hovercraft racing, waypoint-based track editor + AI), `zekeonyoursix` (arcade flight), `urbantactics` (Quake3-style survival shooter — MD3 character rig, MicroPather-based enemy patrol pathfinding, miniaudio sound).

## Building

```bash
git clone --recurse-submodules git@github.com:akadjoker/razor3d.git
cd razor3d
cmake -B build && cmake --build build -j
```

Cloned without `--recurse-submodules`? Run `git submodule update --init`
before configuring. Requires CMake 3.16+, an OpenGL dev package, and SDL2
(demos/games/tests — `core/`+`scene/` themselves only need OpenGL).

Optional: `-DCOREGL_SANITIZE=ON` builds every target with AddressSanitizer +
UndefinedBehaviorSanitizer.

CMake options: `COREGL_BUILD_TESTS`, `COREGL_BUILD_DEMOS`, `COREGL_BUILD_GAMES`
(all default `ON`) — turn off what you don't need for a faster configure.

## Status

Experimental/learning project — architecture and APIs are still moving.
`core/` (this repo's `coregl` submodule) is the stable, reusable half; `scene/`
and everything above it should be expected to change.
