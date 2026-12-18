#include <juce_gui_extra/juce_gui_extra.h>

#include "Engine/Engine.h"
#include "UI/Bridge.h"

class DivisiApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "Divisi"; }
    const juce::String getApplicationVersion() override { return "1.0.0"; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String&) override
    {
        engine = std::make_unique<divisi::Engine>();
        engine->initialise();

        window = std::make_unique<MainWindow> (*engine);
        window->setVisible (true);
    }

    void shutdown() override
    {
        window.reset();
        engine.reset();
    }

    void systemRequestedQuit() override { quit(); }

private:
    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (divisi::Engine& engineToUse)
            : juce::DocumentWindow ("Divisi", juce::Colour (0xff001942),
                                    juce::DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new divisi::Bridge (engineToUse), true);
            setResizable (true, false);
            setResizeLimits (1100, 700, 8000, 5000);
            centreWithSize (1600, 1000);
        }

        void closeButtonPressed() override
        {
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }
    };

    std::unique_ptr<divisi::Engine> engine;
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (DivisiApplication)
