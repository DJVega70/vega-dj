#include "MainComponent.h"

class VegaDJApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String&) override { window = std::make_unique<MainWindow>(); }
    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override { quit(); }

    struct MainWindow : juce::DocumentWindow
    {
        MainWindow() : juce::DocumentWindow ("Vega Productions DJ", Theme::bg, juce::DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, true);
            setResizeLimits (1200, 760, 10000, 10000);
            centreWithSize (getWidth(), getHeight());
            if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                if (d->userArea.getHeight() < getHeight() + 40) setFullScreen (true);
            setVisible (true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

private:
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (VegaDJApplication)
