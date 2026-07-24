#pragma once

#include <string>
#include <vector>

// Editor-wide state that lives OUTSIDE any project — which project to
// reopen on launch, and the recent-projects list for the File menu.
// Persisted once per machine/user, not per project (see Project/
// ProjectSettings for the per-project/per-scene equivalents).
class AppSettings
{
public:
    static AppSettings& instance();

    void Load();
    void Save() const;

    // Moves rootDir to the front of the recent list (deduped, capped),
    // and marks it as the project to auto-reopen next launch.
    void NoteOpenedProject(const std::string& rootDir);

    const std::string& last_project() const { return m_lastProject; }
    const std::vector<std::string>& recent_projects() const { return m_recentProjects; }

    // Folder the New/Open Project and Import Asset dialogs should start
    // in — the last one actually browsed to, so they stop always resetting
    // to the process's cwd (typically bin/, wherever the editor was
    // launched from). Empty = no preference yet, caller falls back to cwd.
    void set_last_browse_dir(const std::string& dir);
    const std::string& last_browse_dir() const { return m_lastBrowseDir; }

    // Window geometry — same monitor/size/position next launch instead of
    // always opening centered at a fixed 1600x900. x/y are in SDL's global
    // desktop coordinate space (spans every monitor), so restoring them
    // verbatim already puts the window back on whichever monitor it was on;
    // no separate "which display" index needed. w/h/x/y are -1 until the
    // first save (main.cpp falls back to its own defaults then).
    void set_window_geometry(int x, int y, int w, int h, bool maximized);
    int window_x() const { return m_windowX; }
    int window_y() const { return m_windowY; }
    int window_w() const { return m_windowW; }
    int window_h() const { return m_windowH; }
    bool window_maximized() const { return m_windowMaximized; }

private:
    std::string SettingsPath() const;

    std::string m_lastProject;
    std::vector<std::string> m_recentProjects;
    std::string m_lastBrowseDir;
    static constexpr size_t kMaxRecent = 8;

    int m_windowX = -1, m_windowY = -1, m_windowW = -1, m_windowH = -1;
    bool m_windowMaximized = false;
};
