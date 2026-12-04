#pragma once
#include "PluginProcessor.h"

class SkopLook;
class ScopeView;
class SegmentedChoice;
class StepChoice;
class ZoomBox;

class SkopEditor : public juce::AudioProcessorEditor
{
public:
    explicit SkopEditor (SkopProcessor&);
    ~SkopEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void refreshForTest();     // pull the latest data into the picture without waiting for the timer

private:
    using ButtonAtt = juce::AudioProcessorValueTreeState::ButtonAttachment;

    SkopProcessor& proc;
    std::unique_ptr<SkopLook> look;
    std::unique_ptr<ScopeView> scope;
    std::unique_ptr<juce::Component> logoLink;
    std::unique_ptr<StepChoice> stepSync, stepAudio;
    std::unique_ptr<SegmentedChoice> modeSel, chanSel, scaleSel;
    std::unique_ptr<ZoomBox> zoomBox;
    std::unique_ptr<juce::ParameterAttachment> modeAtt;
    std::unique_ptr<juce::ResizableCornerComponent> corner;

    juce::ToggleButton autoBtn, freezeBtn, colorBtn;
    std::unique_ptr<ButtonAtt> autoAtt, freezeAtt, colorAtt;
    juce::Image logo;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkopEditor)
};
