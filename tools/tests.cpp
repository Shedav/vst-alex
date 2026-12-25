#include "../Source/PluginProcessor.h"
#include <iostream>

static int failures = 0;
static void check (bool ok, const char* what)
{
    std::cout << (ok ? "ok    " : "FAIL  ") << what << std::endl;
    failures += ok ? 0 : 1;
}

static bool rendersCleanly (std::initializer_list<std::pair<const char*, float>> settings, double sampleRate)
{
    ReeseAudioProcessor p;
    for (auto& s : settings)
    {
        auto* param = p.apvts.getParameter (s.first);
        param->setValueNotifyingHost (param->convertTo0to1 (s.second));
    }
    p.setPlayConfigDetails (0, 2, sampleRate, 512);
    p.prepareToPlay (sampleRate, 512);

    float peak = 0;
    for (int i = 0; i < 200; ++i)
    {
        juce::AudioBuffer<float> b (2, 512);
        juce::MidiBuffer m;
        if (i == 0)   m.addEvent (juce::MidiMessage::noteOn (1, 30, 1.0f), 10);
        if (i == 50)  m.addEvent (juce::MidiMessage::noteOn (1, 42, 0.5f), 0);
        if (i == 100) { m.addEvent (juce::MidiMessage::noteOff (1, 42), 0); m.addEvent (juce::MidiMessage::noteOff (1, 30), 100); }
        p.processBlock (b, m);
        for (int c = 0; c < 2; ++c)
            for (int n = 0; n < 512; ++n)
                if (! std::isfinite (b.getSample (c, n)))
                    return false;
        peak = juce::jmax (peak, b.getMagnitude (0, 512));
    }
    return peak > 0.01f && peak < 1.0f;
}

static void testEditor()
{
    ReeseAudioProcessor p;
    p.setLfoPoints (LfoShape::parse ("0,0,0;0.5,1,0;1,0,0"));
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto* lfo = editor->getChildComponent (0);

    auto at = [&] (float x, float y) { return juce::Point<float> (12 + x * (float) (lfo->getWidth() - 24), (float) lfo->getHeight() - 12 - y * (float) (lfo->getHeight() - 24)); };
    auto event = [&] (juce::Point<float> pos, juce::Point<float> down, int mods, int clicks = 1)
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys (mods),
                                 0, 0, 0, 0, 0, lfo, lfo, now, down, now, clicks, pos != down);
    };
    auto near = [] (float a, float b) { return std::abs (a - b) < 0.01f; };
    constexpr int left = juce::ModifierKeys::leftButtonModifier, right = juce::ModifierKeys::rightButtonModifier, shift = juce::ModifierKeys::shiftModifier;

    const auto a = at (0.25f, 0.2f), b = at (0.313f, 0.63f);
    lfo->mouseDown (event (a, a, left, 2));
    lfo->mouseDoubleClick (event (a, a, left, 2));
    lfo->mouseUp (event (a, a, left, 2));
    check (p.getLfoPoints().size() == 4, "double-click adds a point");

    lfo->mouseDown (event (a, a, left));
    lfo->mouseDrag (event (b, a, left));
    check (near (p.getLfoPoints()[1].x, 0.313f) && near (p.getLfoPoints()[1].y, 0.63f), "drag moves the point");
    lfo->mouseDrag (event (b, a, left | shift));
    lfo->mouseUp (event (b, a, left));
    check (juce::approximatelyEqual (p.getLfoPoints()[1].x, 0.3125f), "Shift snaps to the grid");

    const auto line = at (0.7f, 0.3f);
    lfo->mouseDown (event (line, line, left));
    lfo->mouseDrag (event (line.translated (0, 60), line, left));
    lfo->mouseUp (event (line, line, left));
    check (std::abs (p.getLfoPoints()[2].curve) > 0.3f, "dragging a line bends it");

    const auto top = at (0.5f, 1.0f), first = at (0, 0);
    lfo->mouseDown (event (top, top, right));
    lfo->mouseUp (event (top, top, right));
    check (p.getLfoPoints().size() == 3, "right-click removes a point");
    lfo->mouseDown (event (first, first, right));
    lfo->mouseUp (event (first, first, right));
    check (p.getLfoPoints().size() == 3, "edge points stay");
}

static void testKeyboard()
{
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    ReeseAudioProcessor p;
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
    p.setPlayConfigDetails (0, 2, 44100, 512);
    p.prepareToPlay (44100, 512);

    auto level = [&]
    {
        juce::AudioBuffer<float> b (2, 512);
        juce::MidiBuffer m;
        for (int i = 0; i < 40; ++i)
            p.processBlock (b, m);
        return b.getMagnitude (0, 512);
    };
    auto hasKeyboard = [] (juce::AudioProcessorEditor& editor)
    {
        for (auto* child : editor.getChildren())
            if (dynamic_cast<juce::MidiKeyboardComponent*> (child) != nullptr)
                return true;
        return false;
    };

    // a mouse click cannot be tested here: JUCE accepts it only when the window is topmost on screen
    check (level() < 0.001f, "silent before a key is pressed");
    // 40 blocks of 512 samples at 174 BPM are 0.337 of a bar
    check (std::abs (p.playhead.load() - 0.337f) < 0.01f, "LFO runs at 174 BPM without a host");
    p.screenKeys[30] = true;
    check (level() > 0.01f, "a screen key plays its note");
    p.screenKeys[30] = false;
    check (level() < 0.001f, "releasing the key stops it");

    std::unique_ptr<juce::AudioProcessorEditor> standalone (p.createEditor());
    check (hasKeyboard (*standalone), "Standalone shows the keyboard");
    ReeseAudioProcessor plugin;
    std::unique_ptr<juce::AudioProcessorEditor> inDaw (plugin.createEditor());
    check (! hasKeyboard (*inDaw), "no keyboard inside a DAW");
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;

    ReeseAudioProcessor a, b;
    a.setLfoPoints (LfoShape::parse ("0,0.1,0;0.3,0.9,0.5;1,0.2,0"));
    a.apvts.getParameter ("cutoff")->setValueNotifyingHost (0.77f);
    juce::MemoryBlock saved, again;
    a.getStateInformation (saved);
    b.setStateInformation (saved.getData(), (int) saved.getSize());
    b.getStateInformation (again);
    check (saved == again, "state survives save and load");
    b.setStateInformation ("junk", 4);
    b.getStateInformation (again);
    check (saved == again, "broken state is ignored");

    bool inRange = true;
    for (auto* text : { "", "nan,1,0;1,inf,0", "0.5,2,9;0.2,-4,0" })
        for (auto& q : LfoShape::parse (text))
            inRange = inRange && q.x >= 0 && q.x <= 1 && q.y >= 0 && q.y <= 1;
    check (inRange, "broken LFO text gives a valid shape");

    check (rendersCleanly ({}, 44100), "defaults, 44.1 kHz");
    check (rendersCleanly ({}, 192000), "defaults, 192 kHz");
    check (rendersCleanly ({ { "reso", 1.0f }, { "drive", 1.0f }, { "lfoAmt", 6.0f }, { "cutoff", 8000.0f } }, 48000), "filter at maximum");
    check (rendersCleanly ({ { "waveA", 1.0f }, { "waveB", 2.0f }, { "unison", 9.0f }, { "detune", 100.0f }, { "drift", 4.0f }, { "pitchAmt", -24.0f }, { "glide", 500.0f } }, 48000), "oscillators at maximum");
    check (rendersCleanly ({ { "sustain", 0.0f }, { "decay", 1.0f }, { "release", 5.0f }, { "trig", 1.0f }, { "rate", 8.0f } }, 48000), "short envelope, host trigger");
    testEditor();
    testKeyboard();
    return failures;
}
