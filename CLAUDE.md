# razor3d

Engine (`core/` submodule + `scene/`) split off coregl this session, plus a
new Dear ImGui editor (`editor/`) built on top of it.

## Conventions

- **No smart pointers.** Raw pointers + explicit `delete`, out-params
  instead of `std::pair`/`std::tuple`. Same rule as coregl.
- **No `Co-Authored-By: Claude`** in commit messages — user doesn't want
  Claude listed as a GitHub contributor.
- All demo/game/editor binaries build into a single `<repo root>/bin`
  (`CMAKE_RUNTIME_OUTPUT_DIRECTORY`), not scattered `build/` subdirs.
- Comments stay minimal: only non-obvious WHY. Never reference where code
  was adapted from (e.g. other engines) or prior conversation/planning
  decisions inside code comments — that belongs in commit messages, not
  the source.
- `core/` is a separate git submodule (glcore repo) — treat edits there as
  touching a different repository. `editor/` code that needs SDL should go
  through `editor/src/Device.hpp`, not add an SDL dependency to `coregl`.

## editor/ — architecture

Dear ImGui (**docking branch** — vendored from the full Lumos engine repo,
NOT master/mainline, which has no docking) + ImGuizmo + Material Design
Icons, all under `editor/vendor/`. `editor/vendor/widgets/` is the user's
own pre-built ImGui widget addons (ImGuiConsole, ImGuiPropertyGrid,
ImGuiFileDialog, etc.), reused as-is. `editor` builds at **C++17** (only
target in the repo that does — `ImGuiFileDialog`/`std::filesystem` need it),
set via `set_target_properties(... CXX_STANDARD 17)` in its own
CMakeLists.txt; the rest of the repo stays C++11.

- `main.cpp` — setup/teardown ONLY (`Device` init, ImGui init, construct
  `Editor`, run, shutdown, persist window geometry). No frame-loop logic.
- `Device.hpp/.cpp` — SDL2 window + GL 4.3 core context + coregl
  init/shutdown, editor-only (mirrors `demos/demo_app.hpp`'s `DemoApp` but
  without GIF recording / the `Input::` static system). Not shared with
  demos/games on purpose.
- `Editor.hpp/.cpp` — owns `Scene`, `SceneRenderer`, `CommandStack`,
  `Project*` (null = no project open, falls back to a hardcoded demo
  scene), `ProjectSettings` (sky/shadow/post-process, project-wide),
  selection, the panel vector. `RunFrame()` stays thin: NewFrame →
  dockspace → each panel's `OnImGui()` → Render. No panel-specific ImGui
  calls in `Editor.cpp` itself. Scene switching/project open-close all
  goes through `Editor::SwitchScene`/`OpenProjectAt`/`CreatePendingProject`
  — see `Project.hpp` below.
- `EditorPanel.hpp` — abstract base every panel subclasses.
- `Command.hpp` — `EditorCommand`/`CommandStack` (Do/Undo/Redo), built in
  from the start rather than retrofitted. Each command struct lives next to
  the panel that raises it (e.g. `TransformCommand` in `ViewportPanel.cpp`,
  `DeleteNodeCommand`/`ReparentNodeCommand`/`CreateNodeCommand`/
  `MoveSiblingCommand` in `HierarchyPanel.cpp`), not centralized. Not
  everything is undoable — lighter-weight edits (camera lens fields, light
  fields, cast_shadow/visible/active toggles, texture picks) mutate
  directly, matching the existing "selection is not undoable" precedent.
- `Project.hpp/.cpp` — a project = root folder + ordered scene list +
  active scene index + imported asset manifest + `ProjectSettings`,
  persisted as `<root>/project.json`. `AddScene`/`AddAsset` mint unique
  names/paths. `assets_dir()` (default `"assets"`) is where imports get
  copied to.
- `scene/include/scene/SceneSerializer.hpp` (+ `scene/src/SceneSerializer.cpp`,
  engine-level — **not** in `editor/`, so any future non-editor tool/game
  can save/load a scene too) — JSON save/load for the node tree
  (`<root>/scenes/<name>.scene.json`), and node creation helpers
  (`CreatePrimitiveMeshInstance`, `CreateCamera`, `CreatePointLight`/
  `CreateSpotLight`, `CreateAssetMeshInstance`, `CloneNode`). Covers
  `Node3D` (empty transform, incl. primitives with full segment/ring/slice
  params + Heightfield), `MeshInstance` (primitive or imported-asset mesh +
  material, any `MaterialKind`), `Camera3D`, `PointLight`/`SpotLight`,
  `LensFlareNode`, `BillboardNode`, `WaterNode`/`OceanNode`/`MirrorNode`,
  and `Behavior` + its 7 concrete subclasses (`SaveBehaviorNode`, mutually
  recursive with `SaveNode` since `Behavior` isn't a `Node3D`) — NOT
  terrain/ribbon trails/particles/grass/trees/BSP yet (no panel creates or
  edits those). Every new creatable node type needs BOTH a `SaveNode` and
  `LoadNode` branch or it silently reverts to a generic empty `Node3D` on
  reload (or, for non-`Node3D` types, gets silently dropped) — this exact
  bug has been hit and fixed for LensFlare, Billboard, and Behavior; check
  both when adding a type. `CloneNode` duplicates via the same JSON
  round-trip rather than a separate per-type copy path. Depends on
  `vendor/nlohmann` (root-level, `PRIVATE` include on the `scene` target)
  — the only place in `scene/` with a JSON dependency.
- `AssetImporter.hpp/.cpp` — dispatches an import file to the right
  `AssetManager` loader by extension (`.h3d/.3ds/.obj/.ms3d/.b3d` for
  meshes, anything stb-decodable for textures), and registers a `Project`'s
  whole asset manifest into `AssetManager` on project open
  (`LoadProjectAssets`), before any scene that might reference them loads.
- `AppSettings.hpp/.cpp` — machine-wide state outside any project: last/
  recent project paths, last browsed folder (dialogs stop always resetting
  to cwd), window geometry. Persisted at `~/.razor3d_editor/settings.json`
  (`%APPDATA%` on Windows) — separate from `Project`'s per-project
  `project.json`.
- `panels/` —
  - `ViewportPanel`: `Scene` into an offscreen FBO via
    `SceneRenderer::draw_view`, own orbit/pan/fly camera (+ a top-down
    orthographic 2D mode) + ImGuizmo overlay (translate/rotate/scale, snap
    toggle), click-to-pick (ray vs. world-space `MeshInstance` AABBs),
    selection wire-box, selected camera's frustum wireframe, optional XZ
    grid, FPS overlay. Owns a `Camera3D m_shadowCamera` never added to the
    scene tree, purely to drive `draw_shadow_views()` each frame (see
    gotcha below).
  - `GamePanel`: read-only preview through `Scene::get_active_camera()` —
    same `draw_view()` approach, no fly camera/gizmo/picking. Aspect preset
    + fit mode (Stretch/Letterbox/Crop, via `scene/ViewportFit.hpp`) toolbar.
    No Play/Pause/scene-logic execution yet.
  - `HierarchyPanel`: tree + right-click Create (primitives/camera/lights/
    imported-asset meshes)/Duplicate/Delete/Move Up/Move Down, drag-drop
    reparent (hold Shift while dropping to become a *sibling* of the
    target instead of its child), all undoable.
  - `InspectorPanel`: name/tag/visible/active (every node), transform
    (`Node3D`), camera lens + "Set as Active Camera" (`Camera3D`), light
    color/intensity/range/angles/shadows (`LightNode`), material + texture
    pickers + multi-material slot selector + Kind switcher
    (Basic/Reflective/PBR — swaps the actual `Material` subclass, carrying
    over the shared base fields; see `SwitchMaterialKind()` in
    `InspectorPanel.cpp`), Surfaces list for multi-material meshes (select
    a surface to edit its own material slot, highlights its bounds in the
    Viewport), a blank `MeshInstance` gets `DrawPrimitiveCreator` instead
    (shape combo incl. Heightfield + full segment/ring/slice/heightmap
    params, "Create" button disables itself once built) (`MeshInstance`);
    `DrawLensFlare` (enabled, sun color); `DrawBillboard` (texture, size,
    color, view mode, blend, depth test); `DrawWater` (also handles
    `OceanNode`, dispatched on exact node type since Ocean is-a Water);
    `DrawMirror` (size, tint, reflectivity); `DrawBehaviors` (lists
    attached `Behavior` children + "Add Behavior" combo, no Remove button
    — use the Hierarchy's own Delete instead, since Behaviors appear there
    as normal child nodes; the combo itself is filtered by host type —
    `FreeFlyBehavior`/`OrbitBehavior`/`MayaBehavior`/`CharacterBehavior`
    write position/look-at/mouse-look straight onto the target, so they
    only show up when the selected node is a `Camera3D`; `RotatorBehavior`/
    `OscillateBehavior`/`FollowBehavior` are generic and always show — a
    future Behavior subclass needs to be slotted into one of these two
    buckets in `DrawBehaviors`, not just added to a flat list).
  - `AssetsPanel`: real folder tree mirroring `Project::assets()` grouped
    by path prefix (breadcrumbs, `m_currentFolder` state), List/Grid/
    Details view modes, drag-and-drop source (`kAssetDragDropType` in
    `EditorPanel.hpp`), right-click "Save as .h3d" context menu on non-h3d
    mesh assets.
  - `ConsolePanel`: piped from `gl::Log::SetCallback`.
  - `SettingsPanel`: sky/shadows/post-process, collapsible sections, edits
    `Editor::scene_settings()` (backed by `Project::settings()` — project-
    wide, not per scene) live, docked under Inspector.
- Every panel's own ImGui state (bools, edit buffers, drag state) lives in
  named member variables in that panel's header, one-line comment each —
  never a `static` local inside a draw function (a few small exceptions in
  `InspectorPanel.cpp`/`HierarchyPanel.cpp` for "reset when selection
  changes" buffers, documented inline where they appear).

## Known gotchas (already hit and fixed once — don't reintroduce)

- `Mat4::Perspective(fovY, ...)` takes **degrees**, not radians (does its
  own `Pi/360` conversion internally). Converting to radians before calling
  it silently produces a near-zero FOV that culls all geometry.
- `gl::FrameBuffer::AttachTexture()` binds the FBO and leaves it bound —
  always follow with an explicit `gl::Renderer::BindScreen()` when done, or
  ImGui's own render ends up drawing into the offscreen texture instead of
  the screen (reads as "window opens all black").
- `SceneRenderer::RenderView`/`draw_view()` are `public` (moved from
  `private`) specifically so `ViewportPanel`/`GamePanel` can render with
  their own camera into their own FBO — this is intentional.
- `SceneRenderer::draw_shadow_views()` is also `public` for the same
  reason: `render()` (the screen path) calls it itself from the scene's
  active camera, but `draw_view()` callers get nothing for free — skipping
  this call means the shadow map is never regenerated for that view (reads
  as "shadows exist but never update/match this camera").
- The SSAO/Bloom/Godrays post-process chain now renders in
  `ViewportPanel`/`GamePanel` too via `SceneRenderer::draw_view_post()`
  (extracted from `render()`'s own inline chain into `run_post_chain()`,
  which composites onto an arbitrary `finalTarget`, not just the screen).
- `SceneRenderer::update_lights()` is the same idea again, for local
  point/spot lights: `render()` collects them itself
  (`collect_lights`/`m_lights`) before its own `draw_view()` call;
  `set_light_uniforms()` (called from inside `draw_view()`) just uploads
  whatever `m_lights` currently holds. A `draw_view()` caller that never
  calls `update_lights()` first gets an empty list forever — every
  `PointLight`/`SpotLight` in the scene is silently a no-op (no light, no
  shadow) no matter what's in the tree. Call it once per frame per view,
  same spot as `draw_shadow_views()`.
- The same "`render()`'s screen path does it for free, `draw_view()`/
  `draw_view_post()` callers don't" shape recurs for every secondary
  effect: `update_lensflares()` (lens flares), and now
  `capture_water_and_mirrors()` + `draw_scene_effects()` (water/ocean
  reflection+refraction capture, mirror reflection capture, grass, trees,
  particles, decals, ribbon trails, billboards — all of it was silently a
  no-op in `ViewportPanel`/`GamePanel` until these two wrappers were
  extracted from `render()` and wired into both panels). `capture_water_
  and_mirrors()` must run BEFORE the view's own `draw_view()`/
  `draw_view_post()` call (it renders its own extra views into water/
  mirror FBOs); `draw_scene_effects()` must run AFTER (it draws into
  whatever target the main view used). Any *new* per-frame collect+draw
  pair added to `render()` needs the same treatment — a matching public
  wrapper called from both editor panels — or it'll only ever work in a
  built game via `render()`, never in the editor.
- Every node type that can be created from the Hierarchy needs THREE
  separate hookups to be a first-class citizen in the editor, not just one
  — easy to do only the first and forget the other two (found as a real
  gap for LensFlare/Billboard/Water/Ocean/Mirror/`GrassSystemNode`, fixed
  once for all of them): (1) `SceneSerializer` save/load, (2) an Inspector
  edit section, (3) `PickNodeRec`/the selection-marker block in
  `ViewportPanel.cpp` (click-to-select in 3D + a highlight when selected —
  `MeshInstance` gets its mesh AABB and `Camera3D` its frustum; every other
  type needs its own pick volume approximating its visual footprint, e.g.
  `RaySphereT`/`RayQuadT` + `draw_wire_quad`/`draw_wire_box`). Skipping (3)
  doesn't crash or show up in review of the Inspector code — the type is
  fully editable, it's just invisible to click and stays invisible after
  deselecting, findable only via the Hierarchy tree. Same 3-part checklist
  applies to `NodeIcon()` in `HierarchyPanel.cpp` for a distinct tree icon
  (cosmetic-only, but the same "silently falls back to generic" trap).
- `Behavior` nodes are plain `Node` children that show up as normal rows in
  the Hierarchy tree — selecting one DIRECTLY there (not via its parent)
  must still show its fields. `DrawOneBehavior()` is called from two
  places: `DrawBehaviors()` (iterates a selected `Node3D`'s attached
  Behavior children) AND directly from `InspectorPanel::OnImGui()`'s own
  dispatch chain (`selNode->as<Behavior>()`) for the direct-select case —
  missing the second one means clicking a Behavior in the tree shows
  nothing but name/tag/visible/active, a real gap that existed until
  caught in review.
- `MorphMeshInstance : public MeshInstance` deliberately has no own
  `ClassType`/`NodeType` (its own header comment explains why: it needs to
  inherit `NT_MESHINSTANCE` so `Scene::collect()`/`SceneRenderer` draw it
  exactly like any other mesh, no renderer changes needed) — but that
  means `node->as<MorphMeshInstance>()` is UNSAFE: `is_a()` only checks
  the inherited `NT_MESHINSTANCE`, so it returns a bogus (but non-null)
  pointer for a PLAIN `MeshInstance` too, not just a real
  `MorphMeshInstance`. This is the opposite failure mode from the Behavior
  `NodeType` gotcha below (there, siblings needed their own type to be
  told apart; here, deliberately NOT having one is correct, but makes
  `as<T>()` wrong for this one specific subclass). Use `dynamic_cast`
  instead wherever code needs to tell them apart (RTTI isn't disabled
  anywhere in this repo's CMake) — see `SceneSerializer::SaveNode`/
  `LoadNode` and `InspectorPanel::DrawMorphAnimation`'s dispatch for the
  only two places that currently do.
- `GrassSystemNode`'s clumps are baked into its mesh in whatever space
  they're given (`addClump`/`fillArea`), and `SceneRenderer::draw_grass()`
  uploads **no model matrix** — the node's own `Node3D` position/rotation/
  scale has zero effect on where grass actually renders. Clump positions
  passed to `addClump`/`fillArea` must be world-space already (the Viewport
  grass brush does this via its raycast hit point directly). Moving/
  rotating a `GrassSystemNode` in the Inspector only relocates its own
  gizmo/locator, never the grass.
- Concrete `Behavior` subclasses (`FreeFlyBehavior`, `OrbitBehavior`, etc.)
  each need their **own** `NodeType` value (`NT_BEHAVIOR_FREEFLY`, ...) and
  their own `ClassType`/`is_a()` override — without one, `Node::as<T>()`
  (which checks `is_a(T::ClassType)`) can't distinguish between the 7
  subclasses: they all inherit `Behavior::ClassType = NT_BEHAVIOR`, so
  every `as<AnySpecificBehaviorType>()` call matches every Behavior
  instance regardless of its real type — silently corrupting anything that
  dispatches on it (`SceneSerializer::SaveBehaviorNode`,
  `InspectorPanel::DrawOneBehavior`). Hit for real: a saved/reloaded
  `RotatorBehavior` came back as a `FreeFlyBehavior` in testing. Same
  pattern already used correctly by `PointLight`/`SpotLight` — mirror that
  for any future `Behavior` subclass (or any other class hierarchy dispatched
  via `as<T>()`).
- ImGui `DockBuilder*` setup must run **before** `ImGui::DockSpace()` each
  frame, guarded by `if (!DockBuilderGetNode(id))` so it only builds the
  default layout once. Building it after `DockSpace()` makes every panel
  open as a separate floating window instead of docking.
- Mesh assets need an explicit `->upload()` call after creation
  (`AssetManager::createCube()` etc. don't upload automatically) —
  `collect_grouped()` silently skips any `MeshInstance` whose mesh isn't
  uploaded, with no warning. All the `AssetManager::create*`/`load*`
  helpers already do this internally; only matters if you build a `Mesh`
  by hand.
- `AssetManager::create*`/`load*` return the **existing** entry on a name
  collision — never reuse a display name as the asset registry name for
  two different instances/sizes, or the second silently gets the first's
  geometry. `SceneSerializer`'s primitive creators mint unique
  `editor_<name>_<counter>` registry names for exactly this reason.
- A stale `imgui.ini` from a previous run can make new panels/dock targets
  silently ignore the `DockBuilderDockWindow()` call for them (the saved
  layout doesn't know about the new window, so ImGui auto-places it
  instead) — delete it when a newly added panel isn't landing where the
  code says it should. It's written next to the process's **cwd**, which
  for this repo's usual launch pattern is the repo root, not `bin/` —
  check both.
- `ImGui::PushStyleColor`/`PopStyleColor` must be paired using a value
  **snapshotted before** the widget that might change it, not re-read
  after — `if (x) Push(); if (Button()) x = !x; if (x) Pop();` pops zero or
  two times whenever the click flips `x`, unbalancing ImGui's style stack
  (this crashed the Viewport's grid/snap toggle buttons once). Match the
  gizmo-operation buttons' existing pattern: compute `bool wasX = x;` first,
  branch on that snapshot for both Push and Pop.
- `ImGuiFileDialog` in `Mode::ChooseFolder`: a single click on a directory
  row now descends into it (see `SelectEntry()`'s special case) — it used
  to require a double-click, which read as "can't navigate into folders".
- A `GamePanel`/similar preview whose image can be **larger** than its
  panel (e.g. `ViewportFitMode::Crop`) needs its own
  `BeginChild(..., ImGuiWindowFlags_NoScrollbar | NoScrollWithMouse)`
  around the image — otherwise the oversized content scrolls the *whole*
  window, hiding any toolbar drawn above it.
- Nothing autosaves. `Editor::~Editor()` calls `SaveCurrentScene()` once as
  a last-resort catch-all (so quitting normally doesn't lose e.g. a "Set as
  Active Camera" click that never triggered an explicit save), but a crash
  or force-kill still loses unsaved edits same as any editor without
  autosave.

## Status / what's next

Done: docking layout, Lumos-matching dark theme, MDI icon font, post-
process (SSAO/Bloom/Godrays) working in both editor panels, Viewport
(fly/orbit/pan camera, 2D ortho mode with a scaled-up 3D cursor, gizmo +
snap, click-to-pick, grid, camera frustum gizmo, light gizmos, Unity-style
axis nav gizmo — click a handle to snap, drag to free-orbit, cursor
hover-fade ring, FPS overlay) and Game (active-camera preview, aspect/fit)
panels, Hierarchy (Create menu organized into Special Nodes/3D/2D/Mesh
Asset submenus; create/duplicate/delete/move/reparent-or-promote, all
undoable), Inspector (transform, name/tag/visible/active, camera lens +
active-camera picker, light params, material + textures + multi-slot +
Kind switcher + Surfaces list, primitive shape/dims creator incl.
Heightfield, Lens Flare, Billboard, Water/Ocean, Mirror, Behavior
attach+edit), Console, Settings (collapsible, project-wide). Project
system: New/Open Project, multi-scene switching, asset import (mesh +
texture, single file or whole folder) with a real folder-tree Assets panel
(List/Grid/Details, drag-drop, "Save as .h3d" conversion), per-project
settings, recent-projects + window-geometry persistence. `SceneSerializer`
lives in `scene/` (engine-level), not `editor/`. Local point/spot lights,
lens flares, water/ocean/mirror reflection+refraction, grass, trees,
particles, decals, ribbon trails, and billboards all actually render in
`ViewportPanel`/`GamePanel` now (see the `render()`-parity gotcha above)
— not just the screen `render()` path.

**Phase A (user-confirmed priority) is done**: Behavior components (attach
via Inspector "Add Behavior", all 7 concrete types with full field editing
and save/load), Water/Ocean creation + Inspector, Mirror creation +
Inspector (spawns pre-tilted as a vertical wall mirror), Billboard
creation + Inspector.

Grass painting is also done: Hierarchy > Create > Special Nodes > Grass
spawns a blank `GrassSystemNode`; its Inspector section (`DrawGrassSystem`
in `InspectorPanel.cpp`) has a texture picker, blade-type combo
(Single/Cross/TriCross — switching it recreates the node in place, same
"no in-place shape switch" limit as a primitive `MeshInstance`), wind/
cutout fields, a Clear button, and a Paint Mode toggle + brush radius/
density/size sliders (state lives on `Editor`, see `grass_paint_active()`
etc.). While Paint Mode is on and a `GrassSystemNode` is selected,
`ViewportPanel` repurposes LMB (throttled by distance from the last tick,
not every frame) to scatter clumps at the world-space raycast hit point
under the brush via `fillArea()` + `build()`, and pushes one
`PaintGrassCommand` (undoable) per whole press-to-release stroke, not per
tick — same shape as the gizmo's `TransformCommand`. See the
`draw_grass()`/no-model-matrix gotcha above before touching clump
placement math.

`WayPointNode` (`scene/include/scene/WayPointNode.hpp`, header-only, no
`.cpp`/CMakeLists entry needed) is also done — a set of points ("connection
points" for patrol routes, spline control points, spawn markers, whatever
game code needs) stored LOCAL to the node's own transform (deliberately
NOT world-space like `GrassSystemNode`'s clumps — moving/rotating the node
moves the whole path together, the normal `Node3D` behavior). Created via
Hierarchy > Special Nodes > WayPoint, spawns at the cursor with one point
at local (0,0,0) (so it lands exactly at the cursor for free). Inspector
section is an editable point list (index/X/Y/Z/remove) + "Closed Loop"
checkbox + "Add Point (at 3D Cursor)". This was the first node type where
sub-node selection matters: `Editor::selected_waypoint()` (mirrors
`selected_surface()`'s precedent) tracks which point is being edited, -1 =
none. Clicking a point directly in the Viewport sets both the node AND
that point selected in one click (`PickNodeRec`'s optional
`bestWaypointIndex` out-param). With a point selected, the gizmo attaches
to THAT POINT's world position (Translate only — points have no rotation/
scale) instead of the node's own transform; one `MoveWaypointCommand` per
whole drag, same shape as `TransformCommand`. `SceneRenderer::
draw_waypoint_path()` draws the polyline + per-point wire spheres
(highlighted differently for the selected one). See the "3-part checklist"
gotcha above — this type got all three (serializer, Inspector, pick+
highlight) from the start, unlike the ones that had to be retrofitted.

Animation Phase 1 ("get a character on screen") is done: `.md2`/`.md3`
are importable mesh files now (`AssetImporter::IsMorphMeshFile`), and
`CreateAssetMeshInstance` auto-detects a morph asset (via `AssetManager::
getMorphKeyframes()`, populated by `load_md2_mesh`/`load_md3_mesh`) and
builds a `MorphMeshInstance` instead of a plain `MeshInstance` — same
Hierarchy > Mesh Asset entry, no separate creation UI needed. The
Inspector's "Morph Animation" section (`DrawMorphAnimation`) is hand-
authored clip entry (name/first/last/fps/loop — MD2/MD3 carry no clip
metadata of their own, Quake's `.cfg` convention isn't parsed) + a per-clip
Play button; full save/load round-trip verified. **`MorphMeshInstance`
deliberately has no own `NodeType`** (its own header comment: inherits
`NT_MESHINSTANCE` on purpose so the renderer treats it like any other
mesh) — this means `as<MorphMeshInstance>()` is UNSAFE (it'd wrongly match
a plain `MeshInstance` too, since `is_a()` only checks the inherited type)
and every place that needs to tell them apart uses `dynamic_cast` instead
(the only place in this codebase that does — `SceneSerializer::SaveNode`/
`LoadNode` and `InspectorPanel::DrawMorphAnimation`'s dispatch). RTTI isn't
disabled anywhere in this repo's CMake, so this is safe to lean on.

Still not started: no scrub bar/timeline (`MorphAnimator` has no seek/
`set_time`, only `play()`/crossfade — a real engine addition, not just
UI), skeletal import (`.h3d` SKEL/SKIN, `.anim`, animated `.b3d`/glTF/IQM
via `SkinnedMeshInstance` — `AssetManager::loadSkinnedMesh`/
`loadAnimation` already exist engine-side, zero editor integration),
MD3 tag-based multi-part assembly UI (`TagAttachment` already exists
engine-side for the gluing itself, just needs a Hierarchy/Inspector path),
and any dedicated Animation panel (only makes sense once there's a seek
API to scrub against).

Terrain Phase 1 (`TerrainNode`, plain load-once heightmap terrain) is also
done: Hierarchy > Special Nodes > Terrain spawns a blank `TerrainNode` at
the cursor; the Inspector's `DrawTerrainCreator` (blank-mesh case, same
"picker + Create button, disables itself once built" shape as
`DrawPrimitiveCreator`) picks a heightmap image + width/height/depth +
texture tiling, then calls `load_heightmap()`. `TerrainNode : public
MeshInstance` with its own distinct `NodeType` (`NT_TERRAIN`, unlike
`MorphMeshInstance`) — click-to-pick, the selection wire-box, and
rendering all come for free through the existing `MeshInstance` AABB
path, no `PickNodeRec`/selection-marker/render-parity work needed (unlike
every other node type added this session). `TerrainNode` gained its own
persisted state (`heightmap_path()`/`get_terrain_scale()`/`tex_u()`/
`tex_v()`, set by `load_heightmap()`) purely for `SceneSerializer` to
reload it, since none of that existed as queryable state before.
`SaveMaterialFields()`/`LoadMaterialFields()` were factored out of the
primitive mesh save/load branch (both now shared with terrain) as part of
this — same material persistence a primitive gets. **`TerrainNode`'s own
`get_type()` returns `NT_TERRAIN`, not `NT_MESHINSTANCE`** — it does NOT
fall into the generic `"mesh"` SceneSerializer branch (which checks
`node->get_type() == NT_MESHINSTANCE` exactly), so it needed its own
explicit `"terrain"` type branch or it would've silently saved as an empty
`"node3d"` and lost everything on reload — the same class of bug already
hit for LensFlare/Billboard/Behavior, worth checking for any future
`MeshInstance` subclass with its own `NodeType`.

`ParticleSystemNode` basic editor integration (the highest-value gap noted
below — used by all 3 test games) is done: Hierarchy > Special Nodes >
Particle System spawns a pre-configured small fire/glow burst (unlike
Grass/Terrain, no external asset pick is required to see something — the
node's own ctor defaults already simulate/render). Inspector's
`DrawParticleSystem` covers texture/blend, Play/Pause/Stop, Emission
(mode combo + per-mode params), Shape (combo + per-shape params +
offset/direction/spread), Particle (lifetime/speed/size/color over
life/rotation speed), Physics (gravity/drag/duration/loop), and an Atlas
(flipbook) grid columns/rows Apply/Clear pair. `SceneSerializer` gained a
`"particle_system"` save/load branch covering all of the above (a new
`ReadVec2()` helper joins `ReadVec3`/`ReadVec4` for size_start/size_end).
`ParticleSystemNode` itself gained a block of `const`-returning getters
(no new mutation paths — every edit still goes through the existing
fluent `setXxx()` chain) plus `m_atlasCols`/`m_atlasRows` fields (needed
because `m_atlasFrames` alone can't be split back into a grid shape for
round-tripping). Deliberately NOT covered (explicitly the bigger, separate
"Full Particle editor tied to Prefabs" item below): the generic
`ParticleAffector` list (Vortex/Attractor/Turbulence/ColorOverLifetime/
SizeOverLifetime) — none of the 3 test games use anything beyond plain
gravity/drag, which are their own base fields, not affector-list entries.
`max_particles` is construction-only (fixed-size `m_particles` array, like
Grass's blade type) — shown read-only, no in-place resize. Click-to-pick
and the selected-highlight both use a locator sphere (`RaySphereT`/
`draw_wire_box` at `get_global_position()`), same convention as
`GrassSystemNode` — a `ParticleSystemNode` has no mesh AABB of its own
since billboards are baked at simulate time, not tied to a fixed
footprint.

`TreeSystemNode` editor integration is also done, same overall shape as
Grass (both are static-mesh billboard batches with a paint brush): Hierarchy
> Special Nodes > Tree System spawns with one tree at the cursor (renders
as a plain white cross-quad via `draw_trees()`'s own texture fallback
until a real texture is picked) so it isn't invisible/empty until Paint
Mode is turned on — same convention as Grass. `DrawTreeSystem` in
`InspectorPanel.cpp` covers texture, atlas cols/rows
(the node was purpose-built for one texture holding 4+ tree sprites — see
its own header comment — cell index picked per tree, not per node), wind/
cutout, a Clear button, and a Paint Mode toggle + brush radius/density/
min-max size, plus (new relative to Grass) a "Random Atlas Cell" toggle —
on, each painted tree gets a uniform-random cell like `fillArea()` always
did; off, every tree in the stroke uses one fixed col/row so a user can
paint one species/variant deliberately. That fixed-cell option required
extending the engine's own `TreeSystemNode::fillArea()` with optional
`fixedCol`/`fixedRow` params (default -1 = old random behavior, so
existing game call sites are unaffected) rather than reimplementing the
scatter math in the editor. `TreeSystemNode::Tree` was previously a
*private* nested struct with no accessors at all (no `trees()`, no
`set_trees()`, no `max_trees()` getter, no `atlas_cols()`/`atlas_rows()`
getters) — none of that existed because no code outside the node itself
had ever needed to read its tree list back out before. All of it had to be
added for the Inspector/SceneSerializer/undo command to have anything to
read or write, mirroring `GrassSystemNode::Clump`'s already-public shape.
Pick+highlight uses a locator sphere exactly like Grass, for the same
reason: `draw_trees()` applies no model matrix (positions are baked
world-space at paint time), so the node's own transform is a pure locator
with no mesh AABB to pick against.

Terrain Phase 2-4 (`TerrainLodNode`/`TerrainPagingNode`/`InfiniteTerrainNode`/
`TiledTerrainNode`) are all done now, in one pass — the user's own framing
was "create the nodes and properties, build, then review." All four follow
the established per-type shape (Hierarchy Create entry, dedicated
`InspectorPanel.cpp` section, `SceneSerializer` save/load); what differs is
how each one renders and what "blank" means for it:

- **`TerrainLodNode`** (`DrawTerrainLod`) is a `MeshInstance` (pick/
  highlight free), blank until the Inspector's heightmap+params creator
  runs `load_heightmap()` (same "picker + Create button" shape as
  `TerrainNode`'s own creator). Once built, its whole point over plain
  `TerrainNode` is the height-paint brush: LMB raises, Shift+LMB lowers,
  Ctrl+LMB smooths, held continuously in the Viewport (not throttled by
  distance like the Grass/Tree scatter brushes — a sculpt brush needs
  continuous feedback every frame, strength scaled by dt). One
  `PaintTerrainLodCommand` per whole stroke, snapshotting the ENTIRE
  heightmap before/after via new `height_data()`/`set_height_data()`
  accessors (the node had no way to read or write its height buffer back
  before this — `modify_height()`/`smooth_area()` mutate `m_heightData`
  internally with no public accessor). LOD selection needs the current
  camera fed to it every frame via `set_camera_position()`/
  `set_camera_forward()`, same contract `InfiniteTerrainNode`/
  `TerrainPagingNode` also have — see `SceneRenderer::
  update_terrain_cameras()` below.
- **`InfiniteTerrainNode`** (`DrawInfiniteTerrain`) is a plain `Node3D` —
  it self-renders via child `MeshInstance` patches it creates/evicts
  itself in `_update()`, so (contrary to what this file used to say here)
  it needed NO `SceneRenderer` extraction at all, only the same per-frame
  camera-position feed. Blank until the Inspector's heightmap+configure
  creator runs (`has_terrain()`, new — `m_heights != nullptr`); since it
  has no `MeshInstance` of its own, pick/highlight is a locator sphere
  (same convention as Grass/Tree/Particle) and material assignment gets
  its own small "Create Material" + diffuse/detail/detail-scale block
  (there's no generic `DrawMaterial` to fall back on for a non-
  `MeshInstance` node).
- **`TerrainPagingNode`** (`DrawTerrainPaging`), also a `Node3D`, turned out
  to be the same story as `InfiniteTerrainNode` for its default (non-
  splat) mode: `build_page()` already creates a genuine child `MeshInstance`
  with a normal `Material` when `m_layerCount == 0` — this file previously
  assumed BOTH paging and infinite terrain needed a real `SceneRenderer`
  extraction before rendering in the editor at all; that was only ever
  true for SPLAT mode (`set_layer()`), which draws via `draw_paged_terrain()`
  reading a `m_pagedTerrains` list that only `render()`'s own screen path
  ever populated — exactly the established "editor panels get nothing for
  free" gotcha, just one level removed (the DRAW call already existed and
  was already wired into `draw_view()`; only the COLLECTION was missing).
  Splat layers are still explicitly out of scope (see item 6b below); the
  Inspector covers extent (bounded/infinite), paging params (page size,
  cell size, load/hold radius, prewarm, max pixel error, debug colors),
  heightmap (path + min/max height, applied via an explicit "Apply
  Heightmap" button since `set_heightmap()`'s height function closes over
  the extent/cell size AT CALL TIME — it must run after `set_extent()`/
  `set_cell_size()`, both in the Inspector and in `SceneSerializer::
  LoadNode`), diffuse/detail texture, and fog. No blank/Create gate at all
  — a fresh node already streams flat pages once it has a `Material`.
- **`TiledTerrainNode`** (`DrawTiledTerrain`) is a `MeshInstance` again
  (pick/highlight free). `tilesInSide`/`tilesPerPatch`/`patchLen`/
  `defaultTile` are all constructor-only params with no setters, so its
  blank-state Create button does a full recreate-in-place — same shape as
  `DrawGrassSystem`'s blade-type switch, including the same dangling-
  selection hazard: **`InspectorPanel::OnImGui()`'s dispatch needs the
  identical "bail out if `m_editor->selected() != selNode`" guard right
  after calling `DrawTiledTerrain`**, or the subsequent `as<MeshInstance>()`
  dispatch call for `DrawMesh`/`DrawMaterial` runs on a freed pointer —
  this was caught in review before shipping, not after. Once built, a
  tile painter: a hashed-color palette (golden-ratio hue spacing, since no
  real atlas thumbnail extraction exists to show actual sprite previews)
  to pick the paint ID, and a canvas-based grid (`ImDrawList` rects, NOT
  one `ImGui::Button` per cell — a map above a few dozen cells per side
  would mean thousands of actual widgets) painted by click-drag via new
  `get_tile()`/`set_tile()` accessors (the node had no way to read or
  write individual cells before this either, only whole-map
  `load_tilemap()`).

`SceneRenderer::update_terrain_cameras(scene, camPos, camFwd, fovyDeg,
viewportH)` is the new shared per-frame hook, called once each from
`ViewportPanel`/`GamePanel` right before their own `draw_shadow_views()`
call (same timing as `capture_water_and_mirrors()` — must run BEFORE
`draw_view()`/`draw_view_post()` for this view, not after like
`draw_scene_effects()`). It walks the whole scene tree once and: feeds
`TerrainLodNode` its camera position+forward, `InfiniteTerrainNode` its
camera position, `TerrainPagingNode` its camera position AND
`set_lod_camera()` (the de Boer LOD formula needs fovy+viewport height),
AND repopulates `m_pagedTerrains` (see the `TerrainPagingNode` bullet
above). Unlike every other per-view wrapper in this file, this one isn't
wrapping something `render()`'s own screen path does automatically either
— every demo using one of these node types calls `set_camera_position()`
etc. itself (see `demos/terrain_lod`, `terrain_infinite`,
`terrain_paging`), so this is pure editor convenience, not a gap in
`render()`.

Animation scrub bar + full skeletal (`SkinnedMeshInstance`) editor
integration are both done now, in one pass (user's own framing: "vamos
animation Scrubbar Skeletal"). Two upfront decisions shaped the scope —
asked rather than guessed, since both materially changed the work: the
scrub bar lives in a **new dedicated `AnimationPanel`** (not an inline
Inspector slider), and skeletal-vs-static import detection is **auto-
detected by peeking the file** (not an explicit "Import as Skeletal"
action).

- **Scrub/seek is a real engine addition on both animation systems**, not
  UI-only — neither `MorphAnimator` nor `AnimationLayer` had any way to
  set an exact time before this, only `play()`/crossfade (time only ever
  reset to 0 or advanced by `update(dt)`). Both gained `seek(t)` (drops
  any in-progress crossfade first — a scrub bar wants "this exact pose,"
  not a partial blend) and `time()`; `MorphMeshInstance` additionally
  gained `animation_enabled()`/`set_animation_enabled()` (mirroring
  `SkinnedMeshInstance`, which already had the setter) so Pause actually
  freezes automatic playback instead of the next frame's `dt` advance
  immediately overwriting a scrub position. `SkinnedMeshInstance::seek()`
  seeks layer 0 (the common single-layer case, same convenience
  precedent as `AnimationPlayer::play()`) and forces an immediate re-
  evaluation (`dt=0` update + skeleton evaluate) so dragging the scrub
  head shows the pose right away. `AnimationPlayer` also gained
  `layer_time(i)`/`layer_duration(i)` — const-safe queries that don't
  accidentally grow `m_layers` just to read a value, since `layer(i)`
  itself creates layers on demand.
- **`AnimationPanel`** (new panel, docked bottom tabbed with Console/
  Assets — `editor/src/panels/AnimationPanel.{hpp,cpp}`) shows Play/Pause
  + a time slider for whichever animated node is currently selected.
  Dispatches on `dynamic_cast<MorphMeshInstance*>` first (the established
  "no own NodeType" gotcha — `as<T>()` isn't safe for it), falling back to
  `as<SkinnedMeshInstance>()` (which DOES have its own `NT_SKINNEDMESH`,
  no gotcha there). Reads clip duration from `MorphClip::first/last/fps`
  for morph, `AnimationLayer::duration()` for skeletal.
- **`SkinnedMeshInstance` editor integration was a much bigger gap than
  morph** — before this pass it had zero editor presence at all: no
  Hierarchy create path, no Inspector section, no `SceneSerializer`
  branch, no import routing, and (a real bug independent of any of that)
  it never even rendered or cast shadows in the editor viewport —
  `m_skinnedMeshes` was only ever populated inside `SceneRenderer::
  render()`'s screen path; `draw_shadow_views()`/`draw_view()` (what
  `ViewportPanel`/`GamePanel` actually call) only ever READ that list,
  same "render()-only" gotcha shape as lights/water/mirrors, just not
  previously caught for this node type. Fixed by
  `SceneRenderer::update_skinned_meshes()`, called once per view from both
  panels right before `draw_shadow_views()` (same position as
  `update_lights()`). Viewport pick/highlight uses the shared
  `SkinnedMesh::mesh().bounds()` — the CPU-side BIND-POSE geometry (GPU
  skinning never touches it) — transformed by the instance's world
  matrix; an approximation that doesn't track the live animated pose, but
  far better sized across wildly different character scales than a fixed
  locator sphere.
- **Import auto-detection**: `.h3d`/`.b3d`/`.ms3d` can be EITHER static or
  skeletal (identical magic bytes — telling them apart needs an actual
  chunk-content parse); `AssetImporter::LoadMeshAsset()` now tries
  `AssetManager::loadSkinnedMesh()` first for these three extensions
  (plus `.gltf`/`.glb`/`.iqm`, which are skeletal-only, no static
  fallback), falling back to the static loader on failure. Its signature
  changed from returning `Mesh*` to `bool` with `Mesh*&`/`SkinnedMesh*&`
  out-params (this codebase's own no-`std::pair` convention) since a
  single asset name now resolves to exactly one of two SEPARATE
  AssetManager registries (`getMesh()` vs `getSkinnedMesh()`), never both.
  **Known trade-off, not fixed this pass**: trying the skeletal loader
  first means every ordinary static `.h3d` import (the common case in
  this codebase — `city.h3d`, `sinbad.h3d`, etc.) now pays one extra
  full parse-and-discard (`SkinnedMesh::load()` reads the whole file
  before discovering `m_skeleton.empty()`) plus an expected-failure
  `Log::Error` line. A cheap chunk-HEADER-only sniff (walk `(id,
  length)` pairs checking for a SKEL tag, skipping payload via seek,
  no vertex parsing) would avoid both, but wasn't implemented — flagged
  as a follow-up rather than rushed, since getting the chunk-walk subtly
  wrong would be worse than the noise it's fixing.
- **`.anim` files need a target mesh, decided per-instance, not at
  import time** — `AssetManager::loadAnimation(meshAssetName, path)`
  merges clips into a SHARED `SkinnedMesh`'s own clip list, keyed by the
  MESH's asset name, not tied to any one `SkinnedMeshInstance`. Rather
  than guess which mesh a `.anim` file targets at import time (genuinely
  ambiguous — same shape as the RibbonTrail cross-node-reference question
  flagged earlier), the Inspector's new "Attach Animation" action sets
  `AssetEntry::targetMeshAsset` (new field, persisted in `project.json`)
  the first time a user explicitly attaches one to a specific instance's
  mesh asset. `AssetImporter::LoadProjectAssets()` then reapplies every
  `.anim`→mesh association automatically on project open, in a SECOND
  pass after every mesh asset is already loaded (an anim file is
  meaningless before its target mesh is resident). This keeps
  `SceneSerializer` itself clean of any Project-level dependency — the
  scene file only ever needs the mesh's own asset name (already-
  established `get_asset_name()`/`"asset"` field mechanism, mirrored onto
  `SkinnedMeshInstance` since it didn't have one before), never a raw
  animation path.
- `SkinnedMeshInstance`'s `SceneSerializer` save/load
  (`"skinned_mesh"` type) only persists the asset name + current clip
  name — same "materials come from the file itself, nothing else to
  save" reasoning `NT_MESHINSTANCE`'s own imported-asset branch already
  uses. Cloning now works correctly for it (via the same JSON-round-trip
  `CloneNode` every other type gets) — before this pass, duplicating a
  `SkinnedMeshInstance` would have silently produced an empty `Node3D`,
  same class of bug as the LensFlare/Billboard gap already hit and fixed
  once each.

Not started yet, per the user's own longer wishlist (roughly Phase B
onward, not yet re-confirmed in this priority order — ask before assuming
sequencing):
1. Ribbon Trail creation + Inspector — blocked on a design decision, not
   yet made: `RibbonTrailNode::Chain` holds raw `Node3D*` pointers to
   OTHER scene nodes (an emitter, and for blade chains a second tip
   emitter), and nothing in `SceneSerializer` resolves a cross-node
   reference by path/name after the whole tree loads. Needs a real
   decision on how node references round-trip at all before starting —
   flagged for the user rather than invented solo, per the "think through
   the architecture first" instruction below.
2. Stairs primitive (distance/rise/steps params, generates stacked cubes).
3. ~~Animation timeline panel (MD2/MD3/skeletal keyframe scrubbing)~~ —
   DONE, see the dedicated section below (`AnimationPanel`). MD3 tag-based
   multi-part assembly and skeleton bone/joint editing are still not
   started — no design work done on either yet.
4. ~~Terrain Phase 2-4~~ — DONE, see the dedicated section below. The one
   piece still deliberately out of scope is `TerrainPagingNode`'s splat
   texture-layer blending (`set_layer()`/`set_blend_function()`), which
   needs its own multi-layer blend-map UI — tracked as its own item now
   (6b, next to the Particle affector-list deferral it mirrors).
5. Prefabs system — doesn't exist at all yet; touches `Project`,
   `SceneSerializer`, Assets panel, and Hierarchy. User's own framing: a
   particle emitter (or similar) needs to be authorable as a prefab
   without living in the scene tree itself.
6. Full Particle system editor (tied to Prefabs per the user's own
   framing — author/preview/save a particle behavior as a reusable asset;
   the generic `ParticleAffector` list (Vortex/Attractor/Turbulence/
   ColorOverLifetime/SizeOverLifetime) also still belongs here, not in the
   basic `DrawParticleSystem` section that now exists).
6b. `TerrainPagingNode` splat texture layers (`set_layer()`/
    `set_blend_function()`) — mirrors item 6's deferral shape exactly:
    needs a real multi-layer blend-map UI (which texture per layer, per-
    layer world-size tiling, and some way to author/preview the blend
    function that currently only takes a C++ lambda). The non-splat
    (single diffuse+detail) mode is already fully editor-integrated, see
    the Terrain section below — `m_pagedTerrains` (what
    `draw_paged_terrain()` actually reads) is now kept populated for
    editor panels too by `SceneRenderer::update_terrain_cameras()`, so
    wiring up splat mode is UI work from here, not another render-path
    extraction.
7. `AssetsPanel` REAL thumbnails (actual mesh/anim preview rendering) —
   still not started; Lumos's `Editor/Source/ResourcePanel.h/.cpp` has a
   thumbnail-cache reference if picked back up. What DOES now exist (a
   quick, separate fix — user's own framing: "colors/extension text on the
   icon" makes more sense than nothing until real thumbnails happen):
   `DrawEntryIcon()` in `AssetsPanel.cpp` draws a per-extension-colored
   square + the uppercase extension text (List/Grid; text only at grid-
   tile scale, ≥28px — a list row has no room for it, color alone carries
   the distinction there) instead of one generic `ICON_MDI_CUBE_OUTLINE`
   for every non-texture asset. Colors are curated per known format (see
   `ExtColor()`), not hashed, so related formats read as related (e.g.
   MD2/MD3 share a red family, GLTF/GLB/IQM — always-skeletal per the
   Animation section above — share green); unrecognized future extensions
   fall back to a golden-ratio HSV hash, same technique as the
   `TiledTerrain` tile palette. `DrawDetails()`'s "Type" column also
   switched from a generic Texture/Mesh bucket (which mis-labeled `.anim`
   files as "Mesh") to the real extension.
8. `receive_shadow` per-`MeshInstance` (parallel to the already-shipped
   `cast_shadow`) — needs shader-level work (a per-instance uniform/
   attribute), bigger than `cast_shadow`'s pure collection-side filter.
9. No real Play mode (scene logic execution) — `GamePanel` is a preview
   only; don't add Play/Pause before there's actual runtime logic to gate.
10. 2D nodes — explicitly saved for last, no design work started. User's
    own framing (2026-07-25): Unity-2D style, NOT a separate flat sprite
    renderer — 2D content still goes through the 3D pipeline with real
    depth, ordered via layers rather than a parallel 2D-only render path.
    The Hierarchy's old "2D" Create submenu (just a bare Plane primitive,
    no sprite/billboard/layer semantics — user's own reaction: "isso não
    faz sentido nenhum") was folded into "3D" instead of left as a
    misleading placeholder implying support that doesn't exist yet — pure
    menu cleanup, no design work, doesn't count toward this item.

There's also a running cross-check against the 3 hand-coded games in
`games/` (`zekeonyoursix`, `hoverjet`, `urbantactics`) — the user's stated
long-term goal is editor parity with what they already build in code. As
of 2026-07-25: all three use `ParticleSystemNode` (now basic-editor-
covered, see above — the remaining gap is the Prefab-tied full editor,
item 6), 2 of 3 use `RibbonTrailNode` (blocked on the cross-node-reference
design question, item 1 below), `TreeSystemNode` (now editor-covered, see
above) and `DecalSystemNode` each appear in one. Re-grep
`games/*/src/*.{cpp,hpp}` for node class names before trusting this table
stays current.

User's own stated instruction for this editor: **think through the overall
logic/architecture before bolting on individual features** — batch related
asks into one coherent design pass rather than implementing each in
isolation as it's requested.

Testing: implement, build, hand off — don't spend turns writing temporary
numeric-verification test hooks (the env-gated `Editor` constructor
pattern used earlier this session, see git history) unless explicitly
asked to verify something specific. The user does their own testing
(visual, in the running editor) and would rather get the feature sooner.
Screenshots were already off-limits before this — now the whole "prove it
numerically first" step is too. Still always build before handing off.
