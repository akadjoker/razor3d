#include "Editor.hpp"
#include "EditorPanel.hpp"
#include <scene/SceneSerializer.hpp>
#include "AppSettings.hpp"
#include "AssetImporter.hpp"
#include "panels/ViewportPanel.hpp"
#include "panels/HierarchyPanel.hpp"
#include "panels/InspectorPanel.hpp"
#include "panels/ConsolePanel.hpp"
#include "panels/SettingsPanel.hpp"
#include "panels/AssetsPanel.hpp"
#include "panels/GamePanel.hpp"
#include "panels/AnimationPanel.hpp"

#include <imgui.h>
#include <imgui_internal.h> // DockBuilder* — building the default layout once, see DrawDockspace()
#include <backends/imgui_impl_sdl2.h>
#include <backends/imgui_impl_opengl3.h>
#include <coregl/gl_renderer.hpp>
#include <coregl/gl_log.hpp>

#include <scene/MeshInstance.hpp>
#include <scene/AssetManager.hpp>
#include <scene/Material.hpp>
#include <scene/SkinnedMesh.hpp>
#include <scene/PBRMaterial.hpp>
#include <scene/Mesh.hpp>
#include <scene/MeshLoader.hpp>
#include <scene/Filesystem.hpp>
#include <scene/LensFlareNode.hpp>
#include <filesystem>
#include <vector>
#include <cstdio>
#include <GL/gl.h> // TEMP debug screenshot only, see COREGL_SHOT below

Editor::Editor(SDL_Window* window, void* glContext) : m_window(window), m_glContext(glContext)
{
    m_renderer.init();
    BuildTestScene();
    // The spatial index has to be manually rebuilt after every add/move/
    // remove or it silently drops those instances from culling (they stop
    // rendering AND stop casting shadows) — the editor mutates the tree
    // constantly (create/delete/undo/drag), so it stays off here in favor
    // of the plain tree walk.
    m_renderer.set_use_spatial_index(false);
    BuildPanels();

    // reopen whatever project was open last session, if it's still there —
    // falls back to the BuildTestScene() demo content above if not
    const std::string& lastProject = AppSettings::instance().last_project();
    if (!lastProject.empty()) OpenProjectAt(lastProject);
}

Editor::~Editor()
{
    // otherwise anything done since the last explicit Save Scene / scene
    // switch (including just clicking "Set as Active Camera") is silently
    // lost on quit — there's no autosave, so this is the only remaining
    // point that can catch it
    SaveCurrentScene();

    for (EditorPanel* p : m_panels)
        delete p;
    delete m_project;
}

void Editor::BuildPanels()
{
    // order here is only the initial dock/tab order — docking layout is
    // otherwise entirely user-driven once the window opens
    m_panels.push_back(new ViewportPanel(this));
    m_panels.push_back(new HierarchyPanel(this));
    m_panels.push_back(new InspectorPanel(this));
    m_panels.push_back(new ConsolePanel(this));
    m_panels.push_back(new SettingsPanel(this));
    m_panels.push_back(new AssetsPanel(this));
    m_panels.push_back(new GamePanel(this));
    m_panels.push_back(new AnimationPanel(this));
}

void Editor::BuildTestScene()
{
    // No scene load/save exists yet (see the plan) — Editor always opens
    // onto the same hand-built scene for now, same convention every demo/
    // game in this repo uses for its own startup content.
    assets::AssetManager& assets = assets::AssetManager::instance();

    Mesh* cube = assets.createCube("editor_cube", 1.f, 1.f, 1.f);
    cube->upload();
    Material* cubeMat = m_scene.create_material(0.7f, 0.4f, 0.3f);
    MeshInstance* cubeInst = m_scene.root().create_child<MeshInstance>("Cube");
    cubeInst->set_mesh(cube);
    cubeInst->set_material(cubeMat);

    Mesh* sphere = assets.createSphere("editor_sphere", 0.75f);
    sphere->upload();
    Material* sphereMat = m_scene.create_material(0.3f, 0.5f, 0.8f);
    MeshInstance* sphereInst = m_scene.root().create_child<MeshInstance>("Sphere");
    sphereInst->set_mesh(sphere);
    sphereInst->set_material(sphereMat);
    sphereInst->set_position(2.5f, 0.f, 0.f);

    Mesh* ground = assets.createCube("editor_ground", 10.f, 0.1f, 10.f);
    ground->upload();
    Material* groundMat = m_scene.create_material(0.5f, 0.5f, 0.5f);
    MeshInstance* groundInst = m_scene.root().create_child<MeshInstance>("Ground");
    groundInst->set_mesh(ground);
    groundInst->set_material(groundMat);
    groundInst->set_position(0.f, -1.f, 0.f);

    // light_dir/sky/ambient/shadows-active are SettingsPanel's own state
    // (see ProjectSettings) — it applies its defaults right after
    // construction (BuildPanels(), called after this), not set here to
    // avoid two places owning the same renderer knobs
    m_scene.ready();
}

void Editor::DrawDockspace()
{
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);

    ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                 ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_MenuBar;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::Begin("EditorDockspaceHost", nullptr, hostFlags);
    ImGui::PopStyleVar(3);

    DrawMainMenuBar();

    ImGuiID dockspaceId = ImGui::GetID("EditorDockspace");

    // Default layout, built ONCE — same DockBuilder pattern and ORDER as
    // tmp/Editor/Source's Editor.cpp (BeginDockSpace): the builder block
    // runs BEFORE the ImGui::DockSpace() call below, not after (DockSpace()
    // is what makes an already-built node structure live/interactive each
    // frame — building it afterward was this editor's actual "lost
    // windows" bug, every panel opened as a separate floating window
    // because DockSpace() ran against a not-yet-built node). Only runs the
    // first time this dockspace node exists, so it never fights the user's
    // own rearranging on later frames.
    if (!ImGui::DockBuilderGetNode(dockspaceId))
    {
        ImGui::DockBuilderRemoveNode(dockspaceId);
        ImGui::DockBuilderAddNode(dockspaceId);
        ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);

        ImGuiID dockMain = dockspaceId;
        ImGuiID dockRight = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Right, 0.25f, nullptr, &dockMain);
        ImGuiID dockLeft = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Left, 0.2f, nullptr, &dockMain);
        ImGuiID dockBottom = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Down, 0.25f, nullptr, &dockMain);
        ImGuiID dockRightBottom = ImGui::DockBuilderSplitNode(dockRight, ImGuiDir_Down, 0.4f, nullptr, &dockRight);

        ImGui::DockBuilderDockWindow("Viewport", dockMain);
        ImGui::DockBuilderDockWindow("Game", dockMain); // tabs with Viewport
        ImGui::DockBuilderDockWindow("Hierarchy", dockLeft);
        ImGui::DockBuilderDockWindow("Inspector", dockRight);
        ImGui::DockBuilderDockWindow("Settings", dockRightBottom); // under Inspector, not tabbed with Console — visible without a click
        ImGui::DockBuilderDockWindow("Console", dockBottom);
        ImGui::DockBuilderDockWindow("Assets", dockBottom); // tabs with Console
        ImGui::DockBuilderDockWindow("Animation", dockBottom); // tabs with Console/Assets

        ImGui::DockBuilderFinish(dockspaceId);

        // Viewport (the actual editing view) should be the default active
        // tab over Game (a read-only preview) the first time this layout is
        // ever built — DockBuilderDockWindow call order does NOT decide
        // this (verified empirically), and SetWindowFocus() can't either
        // from right here: the "Viewport" ImGuiWindow doesn't exist yet
        // this frame (its own Begin() hasn't run once), so it silently
        // no-ops. Deferred one frame instead, see its use below.
        m_focusViewportNextFrame = true;
    }

    ImGui::DockSpace(dockspaceId, ImVec2(0.f, 0.f), ImGuiDockNodeFlags_None);

    ImGui::End();

    DrawFileDialog();
    DrawNewProjectSettingsPopup();
    DrawNewSceneNamePopup();
}

void Editor::DrawMainMenuBar()
{
    if (!ImGui::BeginMenuBar()) return;

    if (ImGui::BeginMenu("File"))
    {
        if (ImGui::MenuItem("New Project..."))
        {
            m_pendingFileOp = PendingFileOp::NewProject;
            m_fileDialog.Open(ImGuiFileDialog::Mode::ChooseFolder, BrowseStartDir());
        }
        if (ImGui::MenuItem("Open Project..."))
        {
            m_pendingFileOp = PendingFileOp::OpenProject;
            m_fileDialog.Open(ImGuiFileDialog::Mode::ChooseFolder, BrowseStartDir());
        }
        const std::vector<std::string>& recent = AppSettings::instance().recent_projects();
        if (ImGui::BeginMenu("Recent Projects", !recent.empty()))
        {
            for (const std::string& path : recent)
                if (ImGui::MenuItem(path.c_str())) OpenProjectAt(path);
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Save Scene", nullptr, false, m_project != nullptr)) SaveCurrentScene();
        if (ImGui::MenuItem("Import Asset...", nullptr, false, m_project != nullptr))
        {
            m_pendingFileOp = PendingFileOp::ImportAsset;
            m_fileDialog.Open(ImGuiFileDialog::Mode::OpenFile, m_project->assets_path());
        }
        if (ImGui::MenuItem("Import Folder...", nullptr, false, m_project != nullptr))
        {
            m_pendingFileOp = PendingFileOp::ImportFolder;
            m_fileDialog.Open(ImGuiFileDialog::Mode::ChooseFolder, BrowseStartDir());
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Quit")) m_running = false;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit"))
    {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, m_commands.can_undo())) m_commands.Undo();
        if (ImGui::MenuItem("Redo", "Ctrl+Y", false, m_commands.can_redo())) m_commands.Redo();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Scenes", m_project != nullptr))
    {
        if (m_project)
        {
            for (int i = 0; i < (int)m_project->scenes().size(); ++i)
            {
                const SceneEntry& entry = m_project->scenes()[i];
                bool isActive = i == m_project->active_index();
                if (ImGui::MenuItem(entry.name.c_str(), nullptr, isActive) && !isActive)
                    SwitchScene(m_project->scene_path(entry));
            }
            ImGui::Separator();
            if (ImGui::MenuItem("New Scene...")) m_showNewSceneNamePopup = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Windows"))
    {
        for (EditorPanel* p : m_panels)
        {
            bool active = p->active();
            if (ImGui::MenuItem(p->name(), nullptr, active)) p->set_active(!active);
        }
        ImGui::EndMenu();
    }

    ImGui::EndMenuBar();
}

std::filesystem::path Editor::BrowseStartDir() const
{
    const std::string& last = AppSettings::instance().last_browse_dir();
    std::error_code ec;
    if (!last.empty() && std::filesystem::is_directory(last, ec)) return last;
    return std::filesystem::current_path();
}

void Editor::DrawFileDialog()
{
    if (!m_fileDialog.Render(std::filesystem::current_path(), std::filesystem::current_path(),
                             std::filesystem::current_path()))
        return;
    if (!m_fileDialog.HasResult()) return;

    ImGuiFileDialog::Result result = m_fileDialog.ConsumeResult();
    PendingFileOp op = m_pendingFileOp;
    m_pendingFileOp = PendingFileOp::None;
    if (!result.accepted) return;

    std::string rootDir = result.path.string();
    // remember where the user actually was — folders as-is, files by their
    // containing directory — so the NEXT dialog reopens here instead of cwd
    AppSettings::instance().set_last_browse_dir(
        result.mode == ImGuiFileDialog::Mode::ChooseFolder ? rootDir : result.path.parent_path().string());

    if (op == PendingFileOp::NewProject)
    {
        // actual creation deferred to CreatePendingProject(), once the user
        // confirms the project name (and tweaks starting sky/shadow
        // settings) in the popup — the project gets its OWN subfolder under
        // rootDir, not rootDir itself, so picking e.g. "Documents" doesn't
        // dump scenes/assets/project.json directly into it
        m_pendingProjectParentDir = rootDir;
        std::string suggested = result.path.filename().string();
        std::snprintf(m_pendingProjectNameBuf, sizeof(m_pendingProjectNameBuf), "%s", suggested.c_str());
        m_sceneSettings = ProjectSettings();
        m_showNewProjectSettingsPopup = true;
    }
    else if (op == PendingFileOp::OpenProject)
    {
        OpenProjectAt(rootDir);
    }
    else if (op == PendingFileOp::ImportAsset)
    {
        ImportAssetFile(result.path.string());
    }
    else if (op == PendingFileOp::ImportFolder)
    {
        ImportAssetFolder(rootDir);
    }
}

void Editor::ImportAssetFile(const std::string& sourcePath)
{
    if (!m_project) return;

    if (!IsSupportedAssetFile(sourcePath))
    {
        gl::Log::Error("Import Asset: unsupported file '%s'", sourcePath.c_str());
        return;
    }

    std::string fileName = std::filesystem::path(sourcePath).filename().string();
    std::string assetName = m_project->AddAsset(fileName);
    std::string destPath = m_project->asset_path(m_project->assets().back());

    std::error_code ec;
    if (std::filesystem::path(sourcePath) != std::filesystem::path(destPath))
        std::filesystem::copy_file(sourcePath, destPath, std::filesystem::copy_options::overwrite_existing, ec);

    Mesh* loadedMesh = nullptr;
    SkinnedMesh* loadedSkinned = nullptr;
    bool loaded;
    if (IsAnimationFile(destPath))
    {
        // no target mesh known yet at import time — attached later from
        // the Inspector's "Attach Animation" action (see AssetEntry::
        // targetMeshAsset); the file copy above is the whole job here.
        loaded = true;
    }
    else if (IsSupportedMeshFile(destPath))
    {
        loaded = LoadMeshAsset(assetName, destPath, loadedMesh, loadedSkinned);
    }
    else
    {
        loaded = LoadTextureAsset(assetName, destPath) != nullptr;
    }
    if (ec || !loaded)
    {
        gl::Log::Error("Import Asset: failed to import '%s'", sourcePath.c_str());
        m_project->assets().pop_back();
        return;
    }

    // a mesh loader (OBJ's map_Kd, etc.) can pull in its own textures
    // straight into AssetManager without going through this function — make
    // sure those end up tracked as real Project assets too, so they show up
    // in the Assets panel and are selectable in the Inspector's texture
    // pickers instead of silently reading as "None"
    if (loadedMesh) RegisterMeshTextures(loadedMesh);
    if (loadedSkinned) RegisterSkinnedMeshTextures(loadedSkinned);

    m_project->Save();
}

void Editor::RegisterMeshTextures(Mesh* mesh)
{
    if (!m_project || !mesh) return;
    RegisterMaterialTextures(mesh->materials());
}

void Editor::RegisterSkinnedMeshTextures(SkinnedMesh* mesh)
{
    if (!m_project || !mesh) return;
    RegisterMaterialTextures(mesh->materials());
}

void Editor::RegisterMaterialTextures(const std::vector<Material*>& mats)
{
    for (Material* mat : mats)
    {
        if (!mat) continue;
        RegisterExternalTexture(mat->diffuse);
        RegisterExternalTexture(mat->detail);
        RegisterExternalTexture(mat->lightmap);
        if (PBRMaterial* pbr = mat->as<PBRMaterial>()) RegisterExternalTexture(pbr->normal_map);
    }
}

void Editor::RegisterExternalTexture(gl::Texture* tex)
{
    if (!tex || !m_project) return;

    for (const AssetEntry& e : m_project->assets())
        if (assets::AssetManager::instance().getTexture(e.name.c_str()) == tex) return; // already tracked

    std::string regName = assets::AssetManager::instance().nameForTexture(tex);
    if (regName.empty()) return; // not a named registry entry (e.g. the shared checker fallback)

    std::filesystem::path assetsRoot = std::filesystem::path(m_project->assets_path());
    std::filesystem::path regPath(regName);
    std::filesystem::path onDisk;
    std::string stored;

    if (regPath.is_absolute())
    {
        // some .mtl exporters bake absolute map_Kd paths straight into the
        // file (seen in the wild, unlike the usual path-relative-to-the-
        // .mtl convention) — the mesh loader just registers whatever it
        // was given, so this can arrive as a machine-specific path that
        // would silently break on a different PC. If it happens to live
        // under this project's own assets_dir, store the relative form
        // instead of the raw absolute one; otherwise there's no portable
        // path to save, so skip registering it at all.
        std::error_code relEc;
        std::filesystem::path rel = std::filesystem::relative(regPath, assetsRoot, relEc);
        if (relEc || rel.empty() || rel.native().compare(0, 2, "..") == 0) return;
        onDisk = regPath;
        stored = rel.generic_string();
    }
    else
    {
        onDisk = assetsRoot / regPath;
        stored = regName;
    }

    std::error_code ec;
    if (!std::filesystem::exists(onDisk, ec)) return; // can't locate it, nothing to register

    m_project->assets().push_back(AssetEntry{stored, stored});
}

void Editor::ImportAssetFolder(const std::string& dirPath)
{
    if (!m_project) return;

    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(dirPath, ec);
        it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec) break;
        if (it->is_directory(ec)) continue;
        std::string path = it->path().string();
        if (IsSupportedAssetFile(path)) ImportAssetFile(path);
    }
}

// Shared by SaveMeshInstanceAsH3D (live edited MeshInstance) and
// SaveAssetAsH3D (a Project asset, converted as-loaded, no instance
// involved) — writes mesh+materials as a new .h3d Project asset and
// returns the freshly reloaded Mesh*, or null on failure (already logged).
Mesh* Editor::WriteMeshAsH3DAsset(const std::string& baseName, Mesh* mesh, const std::vector<Material*>& materials,
                                  std::string* outAssetName)
{
    if (!m_project || !mesh) return nullptr;

    std::string assetName = m_project->AddAsset(baseName + ".h3d");
    std::string destPath = m_project->asset_path(m_project->assets().back());

    if (!MeshLoader::save(destPath.c_str(), *mesh, materials))
    {
        gl::Log::Error("Save as .h3d: failed to write '%s'", destPath.c_str());
        m_project->assets().pop_back();
        return nullptr;
    }

    Mesh* reloaded = assets::AssetManager::instance().loadMesh(assetName.c_str(), destPath.c_str());
    if (!reloaded)
    {
        gl::Log::Error("Save as .h3d: wrote '%s' but failed to reload it", destPath.c_str());
        m_project->assets().pop_back();
        return nullptr;
    }

    // capture the .h3d's own asset name BEFORE RegisterMeshTextures runs —
    // it pushes its OWN new asset entries (one per texture), so
    // assets().back() means something completely different by the time
    // this function returns (was silently corrupting mi->set_asset_name()
    // below into a TEXTURE's name, not the mesh's own — found while
    // debugging why a repeatedly re-baked lightmap mesh ended up pointing
    // at garbage assets like "Wall69.png2.h3d")
    if (outAssetName) *outAssetName = assetName;

    RegisterMeshTextures(reloaded);
    m_project->Save();
    return reloaded;
}

void Editor::SaveMeshInstanceAsH3D(MeshInstance* mi)
{
    if (!m_project || !mi || !mi->get_mesh()) return;

    std::string baseName = !mi->get_asset_name().empty()   ? mi->get_asset_name()
                           : !mi->get_primitive_name().empty() ? mi->get_primitive_name()
                                                                : mi->get_name();
    if (baseName.empty()) baseName = "mesh";

    std::string assetName;
    Mesh* reloaded = WriteMeshAsH3DAsset(baseName, mi->get_mesh(), mi->get_materials(), &assetName);
    if (!reloaded) return;

    mi->set_mesh(reloaded);
    mi->set_asset_name(assetName);
    mi->set_primitive_name(std::string());
}

void Editor::SaveAssetAsH3D(const std::string& assetName)
{
    if (!m_project) return;
    Mesh* mesh = assets::AssetManager::instance().getMesh(assetName.c_str());
    if (!mesh) return;

    std::string baseName = std::filesystem::path(assetName).stem().string();
    WriteMeshAsH3DAsset(baseName, mesh, mesh->materials());
}

void Editor::CreatePrimitiveOnInstance(MeshInstance* mi, PrimitiveType type, const PrimitiveDims& dims)
{
    if (!mi || mi->get_mesh()) return;

    Mesh* mesh = CreatePrimitiveMeshAsset(type, mi->get_name(), dims);
    if (!mesh) return;

    mi->set_mesh(mesh);
    mi->set_primitive_name(PrimitiveTypeName(type));
    mi->primitive_dims = Vec3(dims.x, dims.y, dims.z);
    mi->primitive_seg_a = dims.segments_a;
    mi->primitive_seg_b = dims.segments_b;
    mi->primitive_uv_tiles = dims.uv_tiles;
    mi->primitive_heightmap = dims.heightmap;
    mi->primitive_height_scale = dims.height_scale;
}

bool Editor::OpenProjectAt(const std::string& rootDir)
{
    Project* opened = Project::OpenExisting(rootDir);
    if (!opened) return false;

    if (m_project) SaveCurrentScene();
    delete m_project;
    m_project = opened;

    ResetSceneState();
    m_sceneSettings = m_project->settings(); // sky/shadow/post-process are project-wide, not per scene
    // lets any relative asset path (e.g. a Heightfield primitive's source
    // image, stored project-relative for portability) resolve correctly
    // through fs::getFilesystem() — same registered-search-folder mechanism
    // demos already rely on, just pointed at this project's own assets
    fs::getFilesystem().addFolder(m_project->assets_path().c_str());
    LoadProjectAssets(*m_project); // register imported meshes into AssetManager before any scene can reference them
    std::string path = m_project->active_scene_path();
    if (!path.empty()) LoadScene(m_scene, path);
    m_scene.ready();
    ApplySceneSettings();

    AppSettings::instance().NoteOpenedProject(rootDir);
    return true;
}

void Editor::CreatePendingProject()
{
    std::string finalRoot = (std::filesystem::path(m_pendingProjectParentDir) / m_pendingProjectNameBuf).string();

    if (m_project) SaveCurrentScene();
    delete m_project;
    m_project = Project::CreateNew(finalRoot, m_pendingProjectNameBuf);
    m_project->settings() = m_sceneSettings; // whatever the New Project popup was left showing
    std::string firstScenePath = m_project->AddScene("Main");
    m_project->Save();

    fs::getFilesystem().addFolder(m_project->assets_path().c_str()); // see OpenProjectAt's own call for why

    ResetSceneState();
    SaveScene(m_scene, firstScenePath); // persist the empty Main scene
    m_scene.ready();
    ApplySceneSettings();

    AppSettings::instance().NoteOpenedProject(finalRoot);
}

void Editor::DrawNewProjectSettingsPopup()
{
    if (m_showNewProjectSettingsPopup)
    {
        ImGui::OpenPopup("New Project Settings");
        m_showNewProjectSettingsPopup = false;
    }

    if (ImGui::BeginPopupModal("New Project Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("Name", m_pendingProjectNameBuf, sizeof(m_pendingProjectNameBuf));
        std::string finalRoot = (std::filesystem::path(m_pendingProjectParentDir) / m_pendingProjectNameBuf).string();
        ImGui::TextDisabled("%s", finalRoot.c_str());
        ImGui::Separator();

        ImGui::TextUnformatted("Sky");
        ImGui::Checkbox("Sky Enabled", &m_sceneSettings.sky_enabled);
        ImGui::SliderFloat("Time of Day", &m_sceneSettings.time_of_day, 0.f, 24.f, "%.1fh");
        ImGui::ColorEdit3("Ambient Color", &m_sceneSettings.ambient_color.x,
                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);

        ImGui::Spacing();
        ImGui::TextUnformatted("Shadows");
        ImGui::Checkbox("Shadows Active", &m_sceneSettings.shadows_active);
        ImGui::SliderInt("Cascades", &m_sceneSettings.shadow_cascades, 1, 4);
        ImGui::SliderFloat("Distance", &m_sceneSettings.shadow_distance, 10.f, 1000.f, "%.0f");

        ImGui::Spacing();
        bool nameEmpty = m_pendingProjectNameBuf[0] == '\0';
        ImGui::BeginDisabled(nameEmpty);
        if (ImGui::Button("Create Project"))
        {
            CreatePendingProject();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void Editor::DrawNewSceneNamePopup()
{
    if (m_showNewSceneNamePopup)
    {
        ImGui::OpenPopup("New Scene");
        m_showNewSceneNamePopup = false;
    }

    if (ImGui::BeginPopupModal("New Scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("Name", m_newSceneNameBuf, sizeof(m_newSceneNameBuf));
        if (ImGui::Button("Create"))
        {
            SaveCurrentScene(); // saves the scene being left, while it's still the active index
            std::string path = m_project->AddScene(m_newSceneNameBuf); // also moves active_index to the new entry
            m_project->Save();

            ResetSceneState();
            SaveScene(m_scene, path); // persist the new empty scene to disk — settings are project-wide, untouched
            m_scene.ready();

            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void Editor::SaveCurrentScene()
{
    if (!m_project) return;
    std::string path = m_project->active_scene_path();
    if (path.empty()) return;
    SaveScene(m_scene, path);
}

void Editor::ApplySceneSettings()
{
    m_renderer.set_sky_enabled(m_sceneSettings.sky_enabled);
    m_renderer.set_light_dir(TimeOfDayToLightDir(m_sceneSettings.time_of_day));
    m_renderer.set_ambient_color(m_sceneSettings.ambient_color);
    m_renderer.set_shadows_active(m_sceneSettings.shadows_active);
    m_renderer.set_shadow_normal_bias(m_sceneSettings.shadow_normal_bias);
    m_renderer.enable_shadows(m_sceneSettings.shadow_cascades, m_sceneSettings.shadow_resolution,
                              m_sceneSettings.shadow_distance);

    // stored/toggleable, but currently only visible on the screen render()
    // path — see the comment on ProjectSettings' post-process fields
    m_renderer.enable_post(m_sceneSettings.godrays_enabled, m_sceneSettings.ssao_enabled,
                           m_sceneSettings.bloom_enabled);
    m_renderer.set_ssao_enabled(m_sceneSettings.ssao_enabled);
    m_renderer.set_ssao_params(m_sceneSettings.ssao_radius, m_sceneSettings.ssao_strength);
    m_renderer.set_bloom_enabled(m_sceneSettings.bloom_enabled);
    m_renderer.set_bloom_params(m_sceneSettings.bloom_threshold, m_sceneSettings.bloom_intensity);

    // sky/shadow/post-process are project-wide (see Project::settings()) —
    // keep project.json in sync with whatever SettingsPanel/the New Project
    // popup just changed
    if (m_project)
    {
        m_project->settings() = m_sceneSettings;
        m_project->Save();
    }
}

void Editor::ResetSceneState()
{
    m_scene.release_gpu();
    m_scene.clear();
    set_selected(nullptr);
    m_commands.Clear();
}

void Editor::SwitchScene(const std::string& fullPath)
{
    SaveCurrentScene(); // saves at the OLD active index — m_project itself doesn't change here

    for (int i = 0; i < (int)m_project->scenes().size(); ++i)
        if (m_project->scene_path(m_project->scenes()[i]) == fullPath) m_project->set_active_index(i);
    m_project->Save();

    ResetSceneState();
    LoadScene(m_scene, fullPath); // settings are project-wide, untouched by switching scenes
    m_scene.ready();
}

void Editor::RunFrame(float dt)
{
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    // Ctrl+Z / Ctrl+Y checked here, before any panel gets a chance to eat
    // the keypress as text input — matches the plan's "checked before
    // forwarding input to panels" note in Command.hpp's own doc comment.
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput && io.KeyCtrl)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Z)) m_commands.Undo();
        if (ImGui::IsKeyPressed(ImGuiKey_Y)) m_commands.Redo();
    }

    DrawDockspace();

    // one frame late on purpose — see the set site's comment in
    // DrawDockspace(), the "Viewport" ImGuiWindow has to exist first
    if (m_focusViewportNextFrame)
    {
        ImGui::SetWindowFocus("Viewport");
        m_focusViewportNextFrame = false;
    }

    for (EditorPanel* p : m_panels)
        if (p->active()) p->OnImGui();

    m_scene.update(dt);

    // Guaranteed-correct screen bind for the final composite, independent
    // of what any panel did: ViewportPanel's own BindScreen() call (after
    // its draw_view()) only runs when its content region is non-empty —
    // skipped on frames where the dock layout hasn't given it a size yet
    // (e.g. frame 1, before docking settles). Without this, the FBO left
    // bound by ViewportPanel's CONSTRUCTOR (AttachTexture binds the FBO to
    // attach to it, and nothing ever unbound it before the first panel
    // ever ran) stays bound for the WHOLE frame — Clear() and ImGui's own
    // draw both silently land in that throwaway 1x1 offscreen texture
    // instead of the real screen, which reads as "window opens but shows
    // pure black" (not even the clear color) since the actual backbuffer
    // is never touched at all.
    gl::Renderer::BindScreen();

    ImGui::Render();
    int dw, dh;
    SDL_GL_GetDrawableSize(m_window, &dw, &dh);
    gl::Renderer::Viewport(0, 0, dw, dh);
    gl::Renderer::ClearColor(0.1f, 0.1f, 0.1f, 1.f);
    gl::Renderer::Clear(true, true);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    // COREGL_SHOT=1 dumps one ground-truth PPM of the back buffer via
    // glReadPixels right before swap — for headless verification. Raw
    // X11 window capture (xwd/import) can't reliably read GL-rendered
    // (DRI-presented) window content on this setup; this bypasses that.
    // Waits 30 frames first so docking has settled (frame 1's layout is
    // not representative — panels haven't been placed into the dockspace
    // yet).
    static int frameCounter = 0;
    static bool shotWritten = false;
    ++frameCounter;
    if (!shotWritten && frameCounter >= 30 && getenv("COREGL_SHOT"))
    {
        shotWritten = true;
        std::vector<unsigned char> pixels((size_t)dw * dh * 3);
        glReadPixels(0, 0, dw, dh, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
        FILE* f = fopen("/tmp/editor_shot.ppm", "wb");
        if (f)
        {
            fprintf(f, "P6\n%d %d\n255\n", dw, dh);
            for (int y = dh - 1; y >= 0; --y)
                fwrite(pixels.data() + (size_t)y * dw * 3, 1, (size_t)dw * 3, f);
            fclose(f);
            printf("COREGL_SHOT: wrote /tmp/editor_shot.ppm\n");
        }
    }

    SDL_GL_SwapWindow(m_window);
}

void Editor::Run()
{
    Uint64 lastTicks = SDL_GetPerformanceCounter();
    const Uint64 freq = SDL_GetPerformanceFrequency();

    while (m_running)
    {
        SDL_Event ev;
        while (SDL_PollEvent(&ev))
        {
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT) m_running = false;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE &&
                !ImGui::GetIO().WantTextInput)
                m_running = false;
        }
        if (!m_running) break;

        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - lastTicks) / (double)freq);
        lastTicks = now;
        if (dt > 0.1f) dt = 0.1f;

        RunFrame(dt);
    }
}
