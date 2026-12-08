#include "MainComponent.h"
#include "WinPerf.h"

#if JUCE_WINDOWS
extern "C" __declspec(dllimport) unsigned int __stdcall SetErrorMode (unsigned int);
#endif

class VegaDJApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    // the plug-in scanner runs as a second copy of the app (one plug-in per process), so a plug-in that crashes can't take the app down
    static bool isScanChild() { const auto a = getCommandLineParameterArray(); return a.contains (VstRack::scanArg) || a.contains (VstRack::scanSelfTestArg); }
    bool moreThanOneInstanceAllowed() override { return isScanChild(); }

    void initialise (const juce::String&) override
    {
        if (isScanChild())
        {
           #if JUCE_WINDOWS
            SetErrorMode (0x0001 | 0x0002 | 0x8000);   // no "stopped working" box if the plug-in crashes
           #endif
            const auto args = getCommandLineParameterArray();
            if (const int t = args.indexOf (VstRack::scanSelfTestArg); t >= 0)
            {
                // scan one folder exactly the way the app does (parent + one child process per plug-in)
                VstRack r;
                r.scan ({ args[t + 1].unquoted() }, juce::File::getSpecialLocation (juce::File::currentExecutableFile), {});
                juce::String report;
                report << "plugins=" << r.known.getNumTypes() << " skipped=" << r.skippedCount();
                for (auto& d : r.known.getTypes()) report << "\n" << d.name;
                for (auto& b : r.known.getBlacklistedFiles()) report << "\nSKIPPED " << b;
                juce::File (args[t + 2].unquoted()).replaceWithText (report);
                setApplicationReturnValue (r.known.getNumTypes() > 0 ? 0 : 1);
                quit();
                return;
            }
            const int i = args.indexOf (VstRack::scanArg);
            setApplicationReturnValue (VstRack::scanOneFile (args[i + 1].unquoted(), juce::File (args[i + 2].unquoted())) ? 0 : 1);
            quit();
            return;
        }
        winperf::boostProcess();   // P-cores, no power throttling: steady audio on laptops
        window = std::make_unique<MainWindow>();
    }
    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override { quit(); }

    struct MainWindow : juce::DocumentWindow
    {
        MainWindow() : juce::DocumentWindow (edition::name(), Theme::bg, juce::DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, true);
            setResizeLimits (1200, 760, 10000, 10000);
            centreWithSize (getWidth(), getHeight());
            if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                if (edition::controller() || d->userArea.getHeight() < getHeight() + 40) setFullScreen (true);   // the controller edition opens maximised
            setVisible (true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

private:
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (VegaDJApplication)
