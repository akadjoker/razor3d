#include "SettingsPanel.hpp"
#include "../Editor.hpp"
#include <imgui.h>

SettingsPanel::SettingsPanel(Editor* editor) : EditorPanel("Settings", editor)
{
    editor->ApplySceneSettings(); // push defaults onto the renderer so it matches what's shown here from frame 1
}

void SettingsPanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    ProjectSettings& settings = m_editor->scene_settings();
    bool changed = false;

    if (ImGui::CollapsingHeader("Sky", ImGuiTreeNodeFlags_DefaultOpen))
    {
        changed |= ImGui::Checkbox("Sky Enabled", &settings.sky_enabled);
        changed |= ImGui::SliderFloat("Time of Day", &settings.time_of_day, 0.f, 24.f, "%.1fh");
        changed |= ImGui::ColorEdit3("Ambient Color", &settings.ambient_color.x,
                                     ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
    }

    if (ImGui::CollapsingHeader("Shadows"))
    {
        changed |= ImGui::Checkbox("Shadows Active", &settings.shadows_active);
        changed |= ImGui::SliderFloat("Normal Bias", &settings.shadow_normal_bias, 0.f, 0.5f);
        changed |= ImGui::SliderInt("Cascades", &settings.shadow_cascades, 1, 4);
        static const int kResolutions[] = {512, 1024, 2048, 4096};
        static const char* kResolutionLabels[] = {"512", "1024", "2048", "4096"};
        int resIndex = 2;
        for (int i = 0; i < 4; ++i)
            if (kResolutions[i] == settings.shadow_resolution) resIndex = i;
        if (ImGui::Combo("Resolution", &resIndex, kResolutionLabels, 4))
        {
            settings.shadow_resolution = kResolutions[resIndex];
            changed = true;
        }
        changed |= ImGui::SliderFloat("Distance", &settings.shadow_distance, 10.f, 1000.f, "%.0f");
    }

    if (ImGui::CollapsingHeader("Post Process"))
    {
        ImGui::TextDisabled("Screen render() path only — not visible in the Viewport/Game panels yet");
        changed |= ImGui::Checkbox("SSAO", &settings.ssao_enabled);
        changed |= ImGui::SliderFloat("SSAO Radius", &settings.ssao_radius, 0.05f, 3.f);
        changed |= ImGui::SliderFloat("SSAO Strength", &settings.ssao_strength, 0.f, 2.f);
        changed |= ImGui::Checkbox("Bloom", &settings.bloom_enabled);
        changed |= ImGui::SliderFloat("Bloom Threshold", &settings.bloom_threshold, 0.f, 4.f);
        changed |= ImGui::SliderFloat("Bloom Intensity", &settings.bloom_intensity, 0.f, 2.f);
        changed |= ImGui::Checkbox("Godrays", &settings.godrays_enabled);
    }

    ImGui::Spacing();
    if (ImGui::Button("Reset to Defaults"))
    {
        settings = ProjectSettings();
        changed = true;
    }

    if (changed) m_editor->ApplySceneSettings();

    ImGui::End();
}
