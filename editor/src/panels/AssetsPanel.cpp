#include "AssetsPanel.hpp"
#include "../Editor.hpp"
#include "../Project.hpp"
#include "../AssetImporter.hpp"
#include <imgui.h>
#include <IconsMaterialDesignIcons.h>
#include <scene/AssetManager.hpp>
#include <coregl/gl_texture.hpp>

void AssetsPanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    Project* project = m_editor->project();
    if (!project)
    {
        ImGui::TextDisabled("No project open");
        ImGui::End();
        return;
    }

    if (project->assets().empty()) ImGui::TextDisabled("No assets imported yet (File > Import Asset...)");

    for (const AssetEntry& entry : project->assets())
    {
        ImGui::PushID(entry.name.c_str());

        if (IsSupportedTextureFile(entry.relativePath))
        {
            gl::Texture* tex = assets::AssetManager::instance().getTexture(entry.name.c_str());
            if (tex) ImGui::Image((ImTextureID)(intptr_t)tex->GetHandle(), ImVec2(24, 24));
            else ImGui::TextUnformatted(ICON_MDI_IMAGE_OUTLINE);
        }
        else
        {
            ImGui::TextUnformatted(ICON_MDI_CUBE_OUTLINE);
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(entry.name.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", entry.relativePath.c_str());

        ImGui::PopID();
    }

    ImGui::End();
}
