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
        const auto bounds = getLocalBounds().toFloat().reduced(0.75f);
        if (bounds.isEmpty()) return;
        const auto peak = samplePeak.value_or(0.0f);
        const auto db = juce::Decibels::gainToDecibels(peak, -160.0f) + static_cast<float>(getValue());
        const auto ink = db > 0.0f ? RendererVisualStyle::accentOrange() : RendererVisualStyle::waveformCyan();
        const bool hover = isMouseOverOrDragging() || hasKeyboardFocus(false);
        const auto radius = bounds.getHeight() * 0.5f;
        g.setColour(RendererVisualStyle::panelBackground());
        g.fillRoundedRectangle(bounds, radius);
        g.setColour(ink.withAlpha(hover ? 0.17f : 0.09f));
        g.fillRoundedRectangle(bounds, radius);
        g.setColour(ink.withAlpha(hover ? 0.82f : 0.40f));
        g.drawRoundedRectangle(bounds, radius, hasKeyboardFocus(false) ? 1.5f : 1.0f);

        auto body = bounds.reduced(7.0f, 0.0f);
        const bool compact = getWidth() < 135;
        auto badge = body.removeFromLeft(compact ? 24.0f : 60.0f);
        g.setColour(RendererVisualStyle::primaryText());
        g.setFont(ModernTypography::font(10.5f, juce::Font::bold));
        g.drawText(compact ? "32F" : "32 FLOAT", badge.removeFromLeft(compact ? 24.0f : 46.0f), juce::Justification::centred);
        if (!compact)
        {
            const auto x = badge.getX() + 3.0f;
            const auto y = bounds.getCentreY();
            juce::Path wave;
            wave.startNewSubPath(x, y);
            wave.lineTo(x + 2.0f, y);
            wave.lineTo(x + 4.0f, y - 4.0f);
            wave.lineTo(x + 6.0f, y + 3.0f);
            wave.lineTo(x + 8.0f, y);
            g.setColour(ink);
            g.strokePath(wave, juce::PathStrokeType(1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        if (body.getWidth() < 34.0f) return;
        g.setColour(ink.withAlpha(0.36f));
        g.drawVerticalLine(juce::roundToInt(body.getX()), bounds.getY() + 5.0f, bounds.getBottom() - 5.0f);
        body.removeFromLeft(4.0f);
        auto grip = body.removeFromRight(7.0f);
        g.setColour(RendererVisualStyle::secondaryText());
        for (int i = -1; i <= 1; ++i)
            g.fillEllipse(grip.getCentreX(), bounds.getCentreY() + 3.0f * i - 0.8f, 1.6f, 1.6f);
        g.setColour(RendererVisualStyle::primaryText());
        g.setFont(ModernTypography::font(11.0f));
        const auto value = !samplePeak ? juce::String::fromUTF8("…")
            : peak == 0.0f ? juce::String::fromUTF8("−∞")
            : (db > 0.0f ? "+" : "") + juce::String(db, 1);
        g.drawText(value + (getWidth() < 104 ? "" : " dBFS"), body, juce::Justification::centred);
    }

private:
    std::optional<float> samplePeak;
};
}
