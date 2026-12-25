#pragma once

#if __has_include(<JuceHeader.h>)
 #include <JuceHeader.h>          // Projucer
#else
 #include <juce_audio_utils/juce_audio_utils.h> // CMake
#endif
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// Drawn envelope: x and y in 0..1, curve (-1..1) bends the segment up to the next point
struct LfoPoint { float x, y, curve; };

class LfoShape
{
public:
    static constexpr int size = 2048;

    static std::vector<LfoPoint> parse (const juce::String&);
    static juce::String toString (const std::vector<LfoPoint>&);
    static float evaluate (const std::vector<LfoPoint>&, float x);

    void render (const std::vector<LfoPoint>&);
    float read (double phase) const;

private:
    std::array<std::atomic<float>, size> table {};
};

// TPT state-variable filter, 12 dB/oct
struct Svf
{
    float g = 0, k = 1.414f, a1 = 0, a2 = 0, a3 = 0, s1 = 0, s2 = 0, low = 0, band = 0, high = 0;

    void set (float hz, float sampleRate, float q)
    {
        g = std::tan (juce::MathConstants<float>::pi * juce::jmin (hz / sampleRate, 0.49f));
        k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    void process (float x)
    {
        const float v3 = x - s2;
        band = a1 * s1 + a2 * v3;
        low  = s2 + a2 * s1 + a3 * v3;
        s1 = 2.0f * band - s1;
        s2 = 2.0f * low - s2;
        high = x - k * band - low;
    }

    float lp (float x) { process (x); return low; }
    float hp (float x) { process (x); return high; }
    void reset() { s1 = s2 = 0; }
};

class ReeseAudioProcessor : public juce::AudioProcessor
{
public:
    ReeseAudioProcessor();

    void prepareToPlay (double sampleRate, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    void setLfoPoints (const std::vector<LfoPoint>&);
    std::vector<LfoPoint> getLfoPoints() const;

    juce::AudioProcessorValueTreeState apvts;
    std::atomic<float> playhead { 0.0f };
    std::array<std::atomic<bool>, 128> screenKeys {}; // on-screen keyboard keys: written by the window, read by the audio thread

    static const juce::StringArray waveNames, rateNames;
    static const char* const defaultShape;

private:
    static constexpr int oversampling = 4, maxUnison = 9, controlInterval = 16;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    float value (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    void handleMidi (const juce::MidiMessage&);
    void render (float* left, float* right, int numSamples);
    void updateControl();
    float oscillator (int wave, float& phase, float increment) const;

    LfoShape shape;
    std::vector<LfoPoint> points;
    juce::CriticalSection pointsLock;

    double osRate = 176400.0, bpm = 174.0, lfoPhase = 0.0, lfoIncrement = 0.0, driftTime = 0.0;
    int controlCounter = 0;

    juce::ADSR ampEnv;
    std::array<float, 4> ampSettings {};
    std::vector<int> heldNotes;
    std::array<bool, 128> heldScreenKeys {};
    float currentNote = 36, targetNote = 36, velocity = 1, bend = 0, pitchEnv = 0, lfoValue = 0;

    std::array<std::array<float, maxUnison>, 2> phases {};
    float subPhase = 0;
    juce::Random airNoise { 2 };

    // values recalculated once per controlInterval samples
    struct Control
    {
        int waveA = 0, waveB = 0, unison = 1;
        std::array<std::array<float, maxUnison>, 2> inc {};
        std::array<float, maxUnison> panL {}, panR {};
        float subInc = 0, levelA = 0, levelB = 0, sub = 0, drive = 1, air = 0, phaser = 0, width = 0, output = 1, allpass = 0;
    } c;

    struct Channel
    {
        Svf body1, body2, airHp, airTilt, airHp2, airLp, soft1, soft2, dc;
        std::array<Svf, 4> decimate;
        std::array<float, 6> ap {};
    };
    std::array<Channel, 2> channels;
    Svf sideHp;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReeseAudioProcessor)
};
