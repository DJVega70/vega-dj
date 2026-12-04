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

/** Slim centre mixer between the decks (TRIM, HI/MID/LOW, COLOR, CUE, fader per channel + phones / crossfader). */
class MiniMixer : public juce::Component
{
public:
    explicit MiniMixer (Engine&);
    std::function<bool (int deck)> stemsReady;
    std::function<void (int deck)> onPrepareStems;
    void setChannels (std::vector<int> chans) { visible = std::move (chans); resized(); }
    int preferredWidth() const { return 30 + (int) visible.size() * 50; }
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    Engine& engine;
    std::vector<int> visible { 0, 1 };
    struct Strip
    {
        std::unique_ptr<ui::Knob> trim, hi, mid, low, color;
        std::unique_ptr<ui::Key> cue;
        std::array<std::unique_ptr<ui::Key>, 3> stem;
        std::unique_ptr<ui::Fader> fader;
        juce::Rectangle<int> meter, header;
    };
    std::array<Strip, 4> strips;
    ui::Fader crossfader { false, Theme::text };
    ui::Knob headMix { {}, Theme::text };
    juce::Rectangle<int> labelCol, mixLabel;
    std::array<juce::Rectangle<int>, 5> rows;
};
