#include "AnimationPanel.hpp"
#include "../Editor.hpp"
#include <scene/MorphMeshInstance.hpp>
#include <scene/SkinnedMeshInstance.hpp>
#include <imgui.h>
#include <cfloat>

AnimationPanel::AnimationPanel(Editor* editor) : EditorPanel("Animation", editor) {}

void AnimationPanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    Node* sel = m_editor->selected();
    // MorphMeshInstance deliberately has no own NodeType (inherits
    // NT_MESHINSTANCE on purpose — see its own header comment), so as<T>()
    // can't distinguish it from a plain MeshInstance; dynamic_cast is the
    // established workaround everywhere else in this codebase that needs
    // to tell them apart (SceneSerializer, InspectorPanel).
    MorphMeshInstance* morph = sel ? dynamic_cast<MorphMeshInstance*>(sel) : nullptr;
    SkinnedMeshInstance* sk = (!morph && sel) ? sel->as<SkinnedMeshInstance>() : nullptr;

    if (morph) DrawMorph(morph);
    else if (sk) DrawSkinned(sk);
    else ImGui::TextDisabled("Select a Morph or Skinned mesh to scrub its animation");

    ImGui::End();
}

void AnimationPanel::DrawMorph(MorphMeshInstance* morph)
{
    if (morph->current_clip().empty())
    {
        ImGui::TextDisabled("No clip playing — pick one from the Inspector's Morph Animation section");
        return;
    }

    const MorphClip* clip = nullptr;
    for (const auto& kv : morph->clips())
        if (kv.second.name == morph->current_clip())
        {
            clip = &kv.second;
            break;
        }
    if (!clip) return;

    float duration = clip->fps > 0.f ? (float)(clip->last - clip->first) / clip->fps : 0.f;
    ImGui::Text("Clip: %s  (%.2fs, %s)", clip->name.c_str(), duration, clip->loop ? "loop" : "one-shot");

    bool playing = morph->animation_enabled();
    if (ImGui::Button(playing ? "Pause" : "Play")) morph->set_animation_enabled(!playing);

    float t = morph->time();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::SliderFloat("##morphscrub", &t, 0.f, duration > 0.f ? duration : 0.001f, "%.2f s"))
        morph->seek(t);
}

void AnimationPanel::DrawSkinned(SkinnedMeshInstance* sk)
{
    AnimationLayer& layer = sk->animation().layer(0);
    if (layer.current().empty())
    {
        ImGui::TextDisabled("No clip playing — pick one from the Inspector's Skinned Mesh section");
        return;
    }

    float duration = sk->duration();
    ImGui::Text("Clip: %s  (%.2fs)", layer.current().c_str(), duration);

    bool playing = sk->animation_enabled();
    if (ImGui::Button(playing ? "Pause" : "Play")) sk->set_animation_enabled(!playing);

    float t = sk->time();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::SliderFloat("##skscrub", &t, 0.f, duration > 0.f ? duration : 0.001f, "%.2f s"))
        sk->seek(t);
}
