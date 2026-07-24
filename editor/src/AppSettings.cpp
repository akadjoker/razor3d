#include "AppSettings.hpp"
#include <json.hpp>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <cstdlib>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
// Different code paths (a freshly-picked folder from the OS dialog vs. a
// path re-read from JSON) can format the same directory slightly
// differently (trailing separator, ./ segments, ...) — normalize before
// storing/comparing so recent-project dedup actually matches.
std::string Normalize(const std::string& path)
{
    std::error_code ec;
    fs::path p = fs::path(path).lexically_normal();
    return p.string();
}
} // namespace

AppSettings& AppSettings::instance()
{
    static AppSettings s_instance;
    static bool s_loaded = false;
    if (!s_loaded)
    {
        s_instance.Load();
        s_loaded = true;
    }
    return s_instance;
}

std::string AppSettings::SettingsPath() const
{
#if defined(_WIN32)
    const char* home = std::getenv("APPDATA");
#else
    const char* home = std::getenv("HOME");
#endif
    fs::path dir = home ? fs::path(home) / ".razor3d_editor" : fs::path(".razor3d_editor");
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / "settings.json").string();
}

void AppSettings::Load()
{
    std::ifstream f(SettingsPath());
    if (!f.is_open()) return;

    json j;
    try
    {
        f >> j;
    }
    catch (const json::parse_error&)
    {
        return;
    }

    m_lastProject = j.value("last_project", std::string());
    m_lastBrowseDir = j.value("last_browse_dir", std::string());
    m_windowX = j.value("window_x", -1);
    m_windowY = j.value("window_y", -1);
    m_windowW = j.value("window_w", -1);
    m_windowH = j.value("window_h", -1);
    m_windowMaximized = j.value("window_maximized", false);
    m_recentProjects.clear();
    if (j.contains("recent_projects") && j["recent_projects"].is_array())
        for (const json& e : j["recent_projects"])
        {
            std::string p = Normalize(e.get<std::string>());
            if (std::find(m_recentProjects.begin(), m_recentProjects.end(), p) == m_recentProjects.end())
                m_recentProjects.push_back(p);
        }
}

void AppSettings::Save() const
{
    json j;
    j["last_project"] = m_lastProject;
    j["last_browse_dir"] = m_lastBrowseDir;
    j["window_x"] = m_windowX;
    j["window_y"] = m_windowY;
    j["window_w"] = m_windowW;
    j["window_h"] = m_windowH;
    j["window_maximized"] = m_windowMaximized;
    j["recent_projects"] = m_recentProjects;

    std::ofstream f(SettingsPath());
    if (!f.is_open()) return;
    f << j.dump(4);
}

void AppSettings::NoteOpenedProject(const std::string& rootDir)
{
    std::string path = Normalize(rootDir);
    m_recentProjects.erase(std::remove(m_recentProjects.begin(), m_recentProjects.end(), path),
                           m_recentProjects.end());
    m_recentProjects.insert(m_recentProjects.begin(), path);
    if (m_recentProjects.size() > kMaxRecent) m_recentProjects.resize(kMaxRecent);

    m_lastProject = path;
    Save();
}

void AppSettings::set_last_browse_dir(const std::string& dir)
{
    m_lastBrowseDir = Normalize(dir);
    Save();
}

void AppSettings::set_window_geometry(int x, int y, int w, int h, bool maximized)
{
    m_windowX = x;
    m_windowY = y;
    m_windowW = w;
    m_windowH = h;
    m_windowMaximized = maximized;
    Save();
}
