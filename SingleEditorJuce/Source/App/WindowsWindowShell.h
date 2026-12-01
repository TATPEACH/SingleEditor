#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace singleeditor
{
class WindowsWindowShell final
{
public:
    static constexpr int compactCaptionHeight = 24;
    static constexpr int captionButtonSpace = 116;
    static bool sharesTransportRow(const juce::ResizableWindow& window)
    {
        return window.getProperties().getWithDefault("se.workspaceCaption", false)
            && !window.isUsingNativeTitleBar() && window.getWidth() >= 744;
    }

    static juce::BorderSize<int> contentBorder(const juce::DocumentWindow& window, juce::BorderSize<int> border);
    void configureWindow(juce::DocumentWindow& window) const;
    static void setSimplePresentation(juce::DocumentWindow& window, bool simple);
    static juce::Component::WindowControlKind findControlAtPoint(
        const juce::DocumentWindow& window, juce::Point<float> point);
    bool usesNativeFrame() const noexcept;
    bool providesWindowTitleBar() const noexcept;
};
} // namespace singleeditor
