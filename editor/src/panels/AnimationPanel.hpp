#pragma once

#include "../EditorPanel.hpp"

// Scrub bar for whichever animated node is currently selected
// (MorphMeshInstance or SkinnedMeshInstance) — Play/Pause + a time slider
// that seeks the live pose while dragging. Built on top of the seek()/
// animation_enabled() pair both node types gained specifically for this
// (see MorphMeshInstance::seek()/MorphAnimator::seek() and
// SkinnedMeshInstance::seek()/AnimationLayer::seek() — neither node type
// had any way to set an exact time before this, only play()/crossfade).
// Docked at the bottom, tabbed with Console/Assets — see DrawDockspace().
class AnimationPanel : public EditorPanel
{
public:
    explicit AnimationPanel(Editor* editor);
    void OnImGui() override;

private:
    void DrawMorph(class MorphMeshInstance* morph);
    void DrawSkinned(class SkinnedMeshInstance* sk);
};
