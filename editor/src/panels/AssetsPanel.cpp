#include "AssetsPanel.hpp"
#include "../Editor.hpp"
#include "../Project.hpp"
#include "../AssetImporter.hpp"
#include <imgui.h>
#include <IconsMaterialDesignIcons.h>
#include <scene/AssetManager.hpp>
#include <coregl/gl_texture.hpp>
#include <algorithm>
#include <filesystem>
#include <cctype>

namespace
{
// Uppercase extension without the dot ("obj" -> "OBJ") — real thumbnails
// don't exist for anything but textures (no mesh/anim preview rendering),
// so this is the "what kind of file is this" signal in every non-texture
// icon/Details row instead.
std::string ExtLabel(const std::string& path)
{
    std::string ext = std::filesystem::path(path).extension().string();
    if (!ext.empty() && ext[0] == '.') ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)toupper(c); });
    return ext;
}

// Curated colors for the formats this editor actually imports (see
// AssetImporter::IsSupportedMeshFile/IsAnimationFile) — deliberately
// chosen, not hashed, so related formats read as related (the two morph
// formats share a hue family, same for the three skeletal-capable ones
// that also have a static fallback). Anything unrecognized (future
// formats) falls back to a golden-ratio hash, same technique as
// InspectorPanel's TiledTerrain tile palette.
ImU32 ExtColor(const std::string& extUpper)
{
    if (extUpper == "H3D") return IM_COL32(90, 140, 220, 255);   // native format — house blue
    if (extUpper == "OBJ") return IM_COL32(210, 150, 60, 255);   // orange
    if (extUpper == "3DS") return IM_COL32(180, 110, 210, 255);  // purple
    if (extUpper == "B3D") return IM_COL32(90, 170, 150, 255);   // teal (static or skeletal, see AssetImporter)
    if (extUpper == "MS3D") return IM_COL32(150, 170, 90, 255);  // olive (static or skeletal)
    if (extUpper == "GLTF" || extUpper == "GLB") return IM_COL32(90, 190, 130, 255); // green — always skeletal
    if (extUpper == "IQM") return IM_COL32(90, 190, 130, 255);   // same family — always skeletal
    if (extUpper == "MD2" || extUpper == "MD3") return IM_COL32(210, 90, 120, 255); // morph formats — red family
    if (extUpper == "ANIM") return IM_COL32(220, 180, 60, 255);  // clip data, not geometry — stands apart, gold

    gl::u32 h = 2166136261u; // FNV-1a
    for (char c : extUpper) h = (h ^ (gl::u32)c) * 16777619u;
    float hue = fmodf((float)h * 2.3283064e-10f, 1.f); // h / 2^32, spread via golden-ratio-ish hashing already
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(hue, 0.45f, 0.75f, r, g, b);
    return IM_COL32((int)(r * 255), (int)(g * 255), (int)(b * 255), 255);
}

// Selectable's own icon param only takes a texture ID, not a fallback glyph
// — draw whichever's available (real thumbnail for textures; an
// extension-colored square + label for everything else, since there's no
// mesh/anim preview rendering to draw a real thumbnail from).
void DrawEntryIcon(const AssetEntry& entry, float size)
{
    if (IsSupportedTextureFile(entry.relativePath))
    {
        gl::Texture* tex = assets::AssetManager::instance().getTexture(entry.name.c_str());
        if (tex)
        {
            ImGui::Image((ImTextureID)(intptr_t)tex->GetHandle(), ImVec2(size, size));
            return;
        }
    }

    std::string ext = ExtLabel(entry.relativePath);
    ImVec2 cursor = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(cursor, ImVec2(cursor.x + size, cursor.y + size), ExtColor(ext), size * 0.15f);

    // the label only reads at grid-tile scale (~56px) — at list-row scale
    // (~16-20px) there's no room for text, the color alone still carries
    // the at-a-glance distinction between file types there
    if (size >= 28.f && !ext.empty())
    {
        ImVec2 textSize = ImGui::CalcTextSize(ext.c_str());
        ImVec2 textPos(cursor.x + (size - textSize.x) * 0.5f, cursor.y + (size - textSize.y) * 0.5f);
        dl->AddText(ImVec2(textPos.x + 1, textPos.y + 1), IM_COL32(0, 0, 0, 160), ext.c_str());
        dl->AddText(textPos, IM_COL32(255, 255, 255, 255), ext.c_str());
    }
    else
    {
        dl->AddText(ImVec2(cursor.x + size * 0.15f, cursor.y + size * 0.1f), IM_COL32(255, 255, 255, 230),
                   ICON_MDI_CUBE_OUTLINE);
    }
}

// hand-drawn instead of an icon-font glyph — the vendored MDI subset turned
// out not to actually include ICON_MDI_FOLDER/_OUTLINE (rendered as a blank
// tofu box), so this is guaranteed to render regardless of font coverage
// entry.name is the full AssetManager registry key (often the whole
// relativePath, e.g. "textures/maxpayne/Brick48a.jpg") — once browsing
// inside that folder, showing the leaf filename alone reads far more like
// an actual file browser than repeating the path on every row
const char* LeafName(const std::string& name)
{
    size_t slash = name.find_last_of('/');
    return slash == std::string::npos ? name.c_str() : name.c_str() + slash + 1;
}

// must be called right after the row/tile's own primary widget (Selectable/
// InvisibleButton) — BeginDragDropSource() operates on the last submitted
// item. Payload is just the AssetManager registry name (NUL-terminated);
// the drop side (InspectorPanel's texture pickers) resolves it back via
// AssetManager::getTexture() rather than needing a payload-per-asset-kind.
void BeginAssetDragSource(const AssetEntry& entry)
{
    if (ImGui::BeginDragDropSource())
    {
        ImGui::SetDragDropPayload(kAssetDragDropType, entry.name.c_str(), entry.name.size() + 1);
        ImGui::TextUnformatted(LeafName(entry.name));
        ImGui::EndDragDropSource();
    }
}

// must be called right after the row/tile's own primary widget, same as
// BeginAssetDragSource — BeginPopupContextItem() opens on a right-click of
// the last submitted item. Only offered for mesh formats MeshLoader can
// still read back in (obj/3ds/ms3d/b3d) and that aren't already .h3d —
// converting .h3d to itself is a no-op with nothing useful to show.
void DrawAssetContextMenu(Editor* editor, const AssetEntry& entry)
{
    if (!IsSupportedMeshFile(entry.relativePath)) return;
    std::string ext = entry.relativePath.size() >= 4 ? entry.relativePath.substr(entry.relativePath.size() - 4)
                                                      : std::string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)tolower(c); });
    if (ext == ".h3d") return;

    if (ImGui::BeginPopupContextItem())
    {
        if (ImGui::MenuItem("Save as .h3d")) editor->SaveAssetAsH3D(entry.name);
        ImGui::EndPopup();
    }
}

void DrawFolderIcon(ImVec2 pos, float size)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 col = ImGui::GetColorU32(ImGuiCol_HeaderActive);
    float tabH = size * 0.18f;
    float bodyY = pos.y + tabH;
    dl->AddRectFilled(ImVec2(pos.x, pos.y), ImVec2(pos.x + size * 0.45f, bodyY + 1.f), col, 2.f);
    dl->AddRectFilled(ImVec2(pos.x, bodyY), ImVec2(pos.x + size, pos.y + size), col, 2.f);
}
} // namespace

AssetsPanel::FolderContents AssetsPanel::CollectFolder(const Project& project) const
{
    FolderContents out;
    std::string prefix = m_currentFolder.empty() ? std::string() : m_currentFolder + "/";

    for (const AssetEntry& e : project.assets())
    {
        if (!prefix.empty() && e.relativePath.compare(0, prefix.size(), prefix) != 0) continue;

        std::string rest = prefix.empty() ? e.relativePath : e.relativePath.substr(prefix.size());
        size_t slash = rest.find('/');
        if (slash == std::string::npos)
        {
            out.files.push_back(&e);
        }
        else
        {
            std::string seg = rest.substr(0, slash);
            if (std::find(out.subfolders.begin(), out.subfolders.end(), seg) == out.subfolders.end())
                out.subfolders.push_back(seg);
        }
    }
    std::sort(out.subfolders.begin(), out.subfolders.end());
    return out;
}

void AssetsPanel::DrawBreadcrumbs()
{
    if (ImGui::SmallButton("Assets")) m_currentFolder.clear();

    size_t start = 0;
    std::string built;
    while (start <= m_currentFolder.size() && start != std::string::npos)
    {
        size_t slash = m_currentFolder.find('/', start);
        std::string seg =
            m_currentFolder.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (seg.empty()) break;
        built = built.empty() ? seg : built + "/" + seg;

        ImGui::SameLine(0.f, 4.f);
        ImGui::TextUnformatted("/");
        ImGui::SameLine(0.f, 4.f);
        ImGui::PushID(built.c_str());
        if (ImGui::SmallButton(seg.c_str())) m_currentFolder = built;
        ImGui::PopID();

        if (slash == std::string::npos) break;
        start = slash + 1;
    }
}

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

    bool listOn = m_viewMode == ViewMode::List;
    if (listOn) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(ICON_MDI_VIEW_LIST)) m_viewMode = ViewMode::List;
    if (listOn) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("List");
    ImGui::SameLine();

    bool gridOn = m_viewMode == ViewMode::Grid;
    if (gridOn) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(ICON_MDI_VIEW_GRID)) m_viewMode = ViewMode::Grid;
    if (gridOn) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Grid");
    ImGui::SameLine();

    bool detailsOn = m_viewMode == ViewMode::Details;
    if (detailsOn) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(ICON_MDI_VIEW_HEADLINE)) m_viewMode = ViewMode::Details;
    if (detailsOn) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Details");

    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    DrawBreadcrumbs();

    ImGui::Separator();

    if (project->assets().empty())
    {
        ImGui::TextDisabled("No assets imported yet (File > Import Asset...)");
        ImGui::End();
        return;
    }

    FolderContents contents = CollectFolder(*project);
    if (contents.subfolders.empty() && contents.files.empty())
    {
        ImGui::TextDisabled("Empty folder");
        ImGui::End();
        return;
    }

    switch (m_viewMode)
    {
        case ViewMode::List: DrawList(contents); break;
        case ViewMode::Grid: DrawGrid(contents); break;
        case ViewMode::Details: DrawDetails(contents); break;
    }

    ImGui::End();
}

void AssetsPanel::DrawList(const FolderContents& contents)
{
    for (const std::string& folder : contents.subfolders)
    {
        ImGui::PushID(folder.c_str());

        ImVec2 rowStart = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##row", false, ImGuiSelectableFlags_None, ImVec2(0, ImGui::GetTextLineHeight())))
            m_currentFolder = m_currentFolder.empty() ? folder : m_currentFolder + "/" + folder;
        ImGui::SetCursorScreenPos(rowStart);

        DrawFolderIcon(rowStart, ImGui::GetTextLineHeight());
        ImGui::SetCursorScreenPos(ImVec2(rowStart.x + ImGui::GetTextLineHeight() + 4.f, rowStart.y));
        ImGui::TextUnformatted(folder.c_str());

        ImGui::PopID();
    }

    for (const AssetEntry* entryPtr : contents.files)
    {
        const AssetEntry& entry = *entryPtr;
        ImGui::PushID(entry.name.c_str());

        // draw the full-width click target first (establishes the row's
        // height), then rewind the cursor to overlay the icon/label on top
        // of it — SameLine() right after a full-width Selectable would
        // otherwise land past its right edge, not back at the row start
        ImVec2 rowStart = ImGui::GetCursorScreenPos();
        bool selected = m_selectedAsset == entry.name;
        if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_None, ImVec2(0, ImGui::GetTextLineHeight())))
            m_selectedAsset = entry.name;
        bool rowHovered = ImGui::IsItemHovered();
        BeginAssetDragSource(entry);
        DrawAssetContextMenu(m_editor, entry);
        ImGui::SetCursorScreenPos(rowStart);

        DrawEntryIcon(entry, ImGui::GetTextLineHeight());
        ImGui::SameLine();
        ImGui::TextUnformatted(LeafName(entry.name));
        if (rowHovered) ImGui::SetTooltip("%s", entry.relativePath.c_str());

        ImGui::PopID();
    }
}

void AssetsPanel::DrawGrid(const FolderContents& contents)
{
    // SizingStretchSame (not FixedFit) is what makes every column actually
    // come out the same width — FixedFit auto-sizes each column to its
    // content instead, which for a long texture path breaks the whole grid
    // layout (same pattern ImGuiFileDialog's own Grid view already uses)
    const float cellMinWidth = 96.f;
    const float tileHeight = 96.f;
    const float thumbSize = 56.f;
    float avail = ImGui::GetContentRegionAvail().x;
    int columns = std::max(1, (int)(avail / cellMinWidth));

    if (!ImGui::BeginTable("##assets_grid", columns, ImGuiTableFlags_SizingStretchSame)) return;

    auto drawTile = [&](const char* label, const char* tooltip, bool selected, bool isFolder,
                        const AssetEntry* entry) {
        ImGui::TableNextColumn();
        ImGui::PushID(label);

        ImVec2 tileMin = ImGui::GetCursorScreenPos();
        float tileWidth = ImGui::GetContentRegionAvail().x;
        bool clicked = ImGui::InvisibleButton("##tile", ImVec2(tileWidth, tileHeight));
        bool hovered = ImGui::IsItemHovered();
        if (hovered && tooltip) ImGui::SetTooltip("%s", tooltip);
        if (!isFolder)
        {
            BeginAssetDragSource(*entry);
            DrawAssetContextMenu(m_editor, *entry);
        }

        if (ImGui::IsItemVisible())
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (selected || hovered)
                dl->AddRectFilled(tileMin, ImVec2(tileMin.x + tileWidth, tileMin.y + tileHeight),
                                  ImGui::GetColorU32(selected ? ImGuiCol_HeaderActive : ImGuiCol_HeaderHovered), 4.f);

            ImVec2 iconPos(tileMin.x + (tileWidth - thumbSize) * 0.5f, tileMin.y + 4.f);
            if (isFolder) DrawFolderIcon(ImVec2(iconPos.x + thumbSize * 0.25f, iconPos.y), thumbSize * 0.5f);
            else
            {
                ImGui::SetCursorScreenPos(iconPos);
                DrawEntryIcon(*entry, thumbSize);
            }

            ImVec4 clipRect(tileMin.x, tileMin.y, tileMin.x + tileWidth, tileMin.y + tileHeight);
            dl->AddText(nullptr, 0.f, ImVec2(tileMin.x + 2.f, tileMin.y + thumbSize + 10.f),
                       ImGui::GetColorU32(ImGuiCol_Text), label, nullptr, tileWidth, &clipRect);
        }

        ImGui::PopID();
        return clicked;
    };

    for (const std::string& folder : contents.subfolders)
        if (drawTile(folder.c_str(), nullptr, false, true, nullptr))
            m_currentFolder = m_currentFolder.empty() ? folder : m_currentFolder + "/" + folder;

    for (const AssetEntry* entryPtr : contents.files)
        if (drawTile(LeafName(entryPtr->name), entryPtr->relativePath.c_str(), m_selectedAsset == entryPtr->name,
                     false, entryPtr))
            m_selectedAsset = entryPtr->name;

    ImGui::EndTable();
}

void AssetsPanel::DrawDetails(const FolderContents& contents)
{
    if (!ImGui::BeginTable("##assets_details", 3,
                           ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable))
        return;
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.5f);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 70.f);
    ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch, 0.5f);
    ImGui::TableHeadersRow();

    for (const std::string& folder : contents.subfolders)
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushID(folder.c_str());
        if (ImGui::Selectable(folder.c_str(), false, ImGuiSelectableFlags_SpanAllColumns))
            m_currentFolder = m_currentFolder.empty() ? folder : m_currentFolder + "/" + folder;
        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted("Folder");
        ImGui::TableSetColumnIndex(2);
        ImGui::TextUnformatted("");
        ImGui::PopID();
    }

    for (const AssetEntry* entryPtr : contents.files)
    {
        const AssetEntry& entry = *entryPtr;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushID(entry.name.c_str());

        bool selected = m_selectedAsset == entry.name;
        if (ImGui::Selectable(LeafName(entry.name), selected, ImGuiSelectableFlags_SpanAllColumns))
            m_selectedAsset = entry.name;
        BeginAssetDragSource(entry);
        DrawAssetContextMenu(m_editor, entry);

        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(ExtLabel(entry.relativePath).c_str());

        ImGui::TableSetColumnIndex(2);
        ImGui::TextUnformatted(entry.relativePath.c_str());

        ImGui::PopID();
    }

    ImGui::EndTable();
}
