#pragma once
#include <optional>

#include "UI/Renderer/RendererVisualStyle.h"
#include "UI/LookAndFeel/ModernTypography.h"

namespace singleeditor
{
// A relative file trim: the readout is in dBFS, the slider value is a gain in dB.
class FloatPeakControl final : public juce::Slider
{
public:
    FloatPeakControl()
    {
        setComponentID("waveform.floatPeak");
        setName("32-bit float file peak trim");
        setTitle("File peak trim");
        setTooltip("Sample peak in dBFS. Drag up or down to trim the whole 32-bit float file, then Apply. Double-click to reset.");
        setTextValueSuffix(" dB");
        setSliderStyle(RotaryVerticalDrag);
        setTextBoxStyle(NoTextBox, false, 0, 0);
        setRange(-24.0, 24.0, 0.1);
        setMouseDragSensitivity(240);
        setDoubleClickReturnValue(true, 0.0);
        setScrollWheelEnabled(false);
        setWantsKeyboardFocus(true);
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    }

    void setSamplePeak(std::optional<float> peak)
    {
        if (samplePeak == peak) return;
        samplePeak = peak;
        if (peak && *peak > 0.0f)
            setDescription("32-bit float recording. File sample peak "
                           + juce::String(juce::Decibels::gainToDecibels(*peak), 1) + " dBFS.");
        else
            setDescription(peak ? "32-bit float recording. Silent." : "32-bit float recording. Calculating peak.");
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        auto body = getLocalBounds().toFloat().reduced(1.0f);
        if (body.isEmpty()) return;
        const auto ink = RendererVisualStyle::waveformHeadroom(RendererVisualStyle::waveformBlue());
        const auto active = isMouseOverOrDragging() || hasKeyboardFocus(false);
        if (active)
        {
            g.setColour(ink.withAlpha(0.08f));
            g.fillRoundedRectangle(body, 5.0f);
            if (hasKeyboardFocus(false))
            {
                g.setColour(ink.withAlpha(0.65f));
                g.drawRoundedRectangle(body, 5.0f, 1.0f);
            }
        }
        body.reduce(4.0f, 0.0f);
        const auto chip = body.removeFromLeft(30.0f).withSizeKeepingCentre(30.0f, 18.0f);
        g.setColour(ink.withAlpha(RendererVisualStyle::isNight() ? 0.18f : 0.10f));
        g.fillRoundedRectangle(chip, 4.0f);
        g.setColour(ink);
        g.setFont(ModernTypography::font(11.5f, juce::Font::bold));
        g.drawText("32F", chip, juce::Justification::centred);
        body.removeFromLeft(5.0f);

        const auto peak = samplePeak.value_or(0.0f);
        const auto db = juce::Decibels::gainToDecibels(peak, -160.0f) + static_cast<float>(getValue());
        const auto value = !samplePeak ? juce::String::fromUTF8("…")
            : peak == 0.0f ? juce::String::fromUTF8("−∞")
            : (db > 0.0f ? "+" : "") + juce::String(db, 1);
        if (body.getWidth() >= 68.0f)
        {
            const auto grip = body.removeFromRight(10.0f);
            const auto x = grip.getCentreX(), y = grip.getCentreY();
            juce::Path arrows;
            arrows.startNewSubPath(x - 2.4f, y - 1.7f);
            arrows.lineTo(x, y - 4.0f); arrows.lineTo(x + 2.4f, y - 1.7f);
            arrows.startNewSubPath(x - 2.4f, y + 1.7f);
            arrows.lineTo(x, y + 4.0f); arrows.lineTo(x + 2.4f, y + 1.7f);
            g.setColour((active ? ink : RendererVisualStyle::secondaryText()).withMultipliedAlpha(active ? 1.0f : 0.68f));
            g.strokePath(arrows, juce::PathStrokeType(1.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        if (body.getWidth() >= 54.0f)
        {
            const auto unit = body.removeFromRight(26.0f);
            g.setColour(RendererVisualStyle::secondaryText());
            g.setFont(ModernTypography::font(10.5f));
            g.drawText("dBFS", unit, juce::Justification::centredLeft);
        }
        g.setColour(db > 0.0f ? ink : RendererVisualStyle::primaryText());
        g.setFont(ModernTypography::font(12.0f, juce::Font::bold));
        g.drawText(value, body, juce::Justification::centred);
    }

private:
    std::optional<float> samplePeak;
};
}
