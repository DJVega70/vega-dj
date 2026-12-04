#pragma once
#include "Controls.h"
#include "Engine.h"

/** 4-channel mixer (DDJ-1000 layout), SOUND COLOR FX selector, crossfader, headphones, BEAT FX unit. */
class MixerView : public juce::Component
{
public:
    explicit MixerView (Engine&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void refresh();

private:
    Engine& engine;
    struct Strip
    {
        std::unique_ptr<ui::Knob> trim, hi, mid, low, color;
        std::unique_ptr<ui::Key> cue, xf;
        std::unique_ptr<ui::Fader> fader;
        juce::Rectangle<int> meter, header;
    };
    std::array<Strip, 4> strips;
    juce::OwnedArray<ui::Key> colorKeys;
    ui::Fader crossfader { false, Theme::text };
    ui::Knob headMix { "PHONES MIX", Theme::text }, samplerVol { "SAMPLER", Theme::purple }, fxLevel { "LEVEL/DEPTH", Theme::red };
    ui::Key masterCue { "MASTER CUE", Theme::orange }, samplerCue { "SMP CUE", Theme::orange }, fxOn { "FX ON", Theme::red },
            beatLeft { "<", Theme::red }, beatRight { ">", Theme::red };
    juce::Rectangle<int> fxTypeArea, fxChArea, masterMeterArea, fxBeatArea, labelGutter;
    std::array<juce::Rectangle<int>, 5> knobRows;
};
