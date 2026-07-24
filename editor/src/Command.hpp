#pragma once

#include <vector>

// Undo/redo, built in from the start rather than retrofitted later (every
// panel that mutates scene state has to be revisited once undo exists —
// cheaper to require it from the first commit than bolt it on after).
//
// Only DATA-changing actions go through this — transform edits (gizmo drag
// end, inspector value commit), material property edits. Selection changes
// and camera movement are never undoable, same convention every editor
// uses (undo is for scene data, not view/UI state).
//
// Each undoable action is its own small EditorCommand subclass declared
// next to the panel that raises it (e.g. a TransformCommand lives in
// ViewportPanel.hpp/InspectorPanel.hpp, not centralized here) — this file
// only holds the interface and the stack itself.

class EditorCommand
{
public:
    virtual ~EditorCommand() = default;
    virtual void Do() = 0;
    virtual void Undo() = 0;
};

class CommandStack
{
public:
    ~CommandStack() { Clear(); }

    // Runs cmd->Do(), takes ownership, pushes onto the undo stack, and
    // clears the redo stack (a fresh action invalidates whatever redo
    // history existed — standard editor behavior).
    void Execute(EditorCommand* cmd)
    {
        cmd->Do();
        m_undo.push_back(cmd);
        for (EditorCommand* c : m_redo)
            delete c;
        m_redo.clear();
    }

    void Undo()
    {
        if (m_undo.empty()) return;
        EditorCommand* cmd = m_undo.back();
        m_undo.pop_back();
        cmd->Undo();
        m_redo.push_back(cmd);
    }

    void Redo()
    {
        if (m_redo.empty()) return;
        EditorCommand* cmd = m_redo.back();
        m_redo.pop_back();
        cmd->Do();
        m_undo.push_back(cmd);
    }

    bool can_undo() const { return !m_undo.empty(); }
    bool can_redo() const { return !m_redo.empty(); }

    void Clear()
    {
        for (EditorCommand* c : m_undo)
            delete c;
        for (EditorCommand* c : m_redo)
            delete c;
        m_undo.clear();
        m_redo.clear();
    }

private:
    std::vector<EditorCommand*> m_undo; // oldest-first; back() is the most recent action
    std::vector<EditorCommand*> m_redo; // populated by Undo(), drained by Redo()
};
