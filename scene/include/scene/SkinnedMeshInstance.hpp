#pragma once

#include "scene/Node3D.hpp"
#include "scene/AnimationPlayer.hpp"
#include "scene/Skeleton.hpp"
#include <string>
#include <vector>

class SkinnedMesh;
class Material;

// One animated character in the scene (Ogre's Entity): points at a shared
// SkinnedMesh and owns only its STATE — the animation player, the pose
// buffers and the skinning palette the renderer uploads as u_bones[].
// _update(dt) advances the animation and evaluates the skeleton, so bone
// attachments (children) read fresh globals in the same frame.
class SkinnedMeshInstance : public Node3D
{
public:
    static constexpr NodeType ClassType = NT_SKINNEDMESH;

    explicit SkinnedMeshInstance(const std::string& name = "skinned");

    bool is_a(NodeType t) const override { return t == NT_SKINNEDMESH || Node3D::is_a(t); }

    void set_mesh(SkinnedMesh* shared); // not owned; binds the player
    SkinnedMesh* get_mesh() const { return m_shared; }

    // which AssetManager/Project asset this instance's mesh came from —
    // same convention as MeshInstance::get_asset_name()/set_asset_name(),
    // needed for SceneSerializer persistence and the Inspector's "Attach
    // Animation" action (which mesh asset should AssetManager::
    // loadAnimation() merge clips into).
    void set_asset_name(const std::string& name) { m_assetName = name; }
    const std::string& get_asset_name() const { return m_assetName; }

    // single material for the whole character (legacy path — equivalent
    // to set_materials({m}))
    void set_material(Material* m) { m_materials.assign(1, m); }
    Material* get_material(int index) const
    {
        return (index < 0 || index >= (int)m_materials.size()) ? nullptr : m_materials[index];
    }
    int material_count() const { return (int)m_materials.size(); }

    // appends an empty slot and returns it for the caller to fill in place
    Material* add_material()
    {
        m_materials.push_back(nullptr);
        return m_materials.back();
    }

    // per-surface materials, same convention as MeshInstance: index i
    // matches Surface::material_slot == i on the shared mesh (see
    // SkinnedMesh::material_infos() for what the exporter recorded per
    // slot). A surface whose slot is out of range falls back to
    // materials[0], then to a flat default if the vector is empty.
    void set_materials(const std::vector<Material*>& m) { m_materials = m; }
    const std::vector<Material*>& get_materials() const { return m_materials; }

    AnimationPlayer& animation() { return m_player; }

    // evaluated this frame by _update
    const std::vector<Mat4>& palette() const { return m_palette; }        // u_bones[]
    const std::vector<Mat4>& bone_globals() const { return m_globals; }   // attachments
    int bone_global_index(const char* boneName) const;                    // -1 missing

    // freeze/resume the whole character (editor, off-screen throttling)
    void set_animation_enabled(bool on) { m_animate = on; }
    bool animation_enabled() const { return m_animate; }

    // Scrub bar support (Animation panel): seeks layer 0 (the common
    // single-layer case, same convenience precedent as play()/
    // AnimationPlayer::play()) and forces an immediate re-evaluation
    // (dt=0 update + skeleton evaluate) so dragging the scrub head shows
    // the pose right away instead of waiting for the next real _update().
    void seek(float t);
    float time() const { return m_player.layer_time(0); }
    float duration() const { return m_player.layer_duration(0); }

    void _update(float dt) override;
    void _release_gpu() override;

private:
    SkinnedMesh* m_shared = nullptr;
    std::vector<Material*> m_materials;
    AnimationPlayer m_player;
    std::vector<LocalPose> m_locals;
    std::vector<Mat4> m_globals;
    std::vector<Mat4> m_palette;
    bool m_animate = true;
    std::string m_assetName;
};
