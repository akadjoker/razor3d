#include "SettingsPanel.hpp"
#include "../Editor.hpp"
#include <imgui.h>
#include <imgui_stdlib.h>

SettingsPanel::SettingsPanel(Editor* editor) : EditorPanel("Settings", editor)
{
    Apply(); // push defaults onto the renderer so it matches what's shown here from frame 1
}

void SettingsPanel::Apply()
{
    SceneRenderer& r = m_editor->renderer();
    r.set_sky_enabled(m_settings.sky_enabled);
    r.set_light_dir(TimeOfDayToLightDir(m_settings.time_of_day));
    r.set_ambient_color(m_settings.ambient_color);
    r.set_shadows_active(m_settings.shadows_active);
    r.set_shadow_normal_bias(m_settings.shadow_normal_bias);
}

void SettingsPanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    bool changed = false;

    ImGui::TextUnformatted("Sky");
    ImGui::Separator();
    changed |= ImGui::Checkbox("Sky Enabled", &m_settings.sky_enabled);
    changed |= ImGui::SliderFloat("Time of Day", &m_settings.time_of_day, 0.f, 24.f, "%.1fh");
    changed |= ImGui::ColorEdit3("Ambient Color", &m_settings.ambient_color.x,
                                 ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);

    ImGui::Spacing();
    ImGui::TextUnformatted("Shadows");
    ImGui::Separator();
    changed |= ImGui::Checkbox("Shadows Active", &m_settings.shadows_active);
    changed |= ImGui::SliderFloat("Normal Bias", &m_settings.shadow_normal_bias, 0.f, 0.5f);

    if (changed) Apply();

    ImGui::Spacing();
    ImGui::TextUnformatted("Project File");
    ImGui::Separator();
    ImGui::InputText("Path", m_pathBuf, sizeof(m_pathBuf));
    ImGui::SameLine();
    if (ImGui::Button("Save")) m_settings.Save(m_pathBuf);
    ImGui::SameLine();
    if (ImGui::Button("Load"))
    {
        if (m_settings.Load(m_pathBuf)) Apply();
    }

    ImGui::End();
}
