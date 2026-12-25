#include "PluginProcessor.h"
#include <algorithm>

using juce::jlimit;
using juce::jmap;
using APVTS = juce::AudioProcessorValueTreeState;

//==============================================================================
// Drawable LFO envelope

std::vector<LfoPoint> LfoShape::parse (const juce::String& text)
{
    std::vector<LfoPoint> result;

    for (auto& token : juce::StringArray::fromTokens (text, ";", ""))
    {
        auto v = juce::StringArray::fromTokens (token, ",", "");
        if (v.size() != 3 || result.size() >= 128)
            continue;

        const LfoPoint p { v[0].getFloatValue(), v[1].getFloatValue(), v[2].getFloatValue() };
        if (std::isfinite (p.x) && std::isfinite (p.y) && std::isfinite (p.curve))
            result.push_back ({ jlimit (0.0f, 1.0f, p.x), jlimit (0.0f, 1.0f, p.y), jlimit (-1.0f, 1.0f, p.curve) });
    }

    if (result.size() < 2)
        return { { 0, 1, 0 }, { 1, 0, 0 } };

    std::stable_sort (result.begin(), result.end(), [] (auto& a, auto& b) { return a.x < b.x; });
    result.front().x = 0.0f;
    result.back().x = 1.0f;
    return result;
}

juce::String LfoShape::toString (const std::vector<LfoPoint>& pts)
{
    juce::StringArray tokens;
    for (auto& p : pts)
        tokens.add (juce::String (p.x, 4) + "," + juce::String (p.y, 4) + "," + juce::String (p.curve, 3));
    return tokens.joinIntoString (";");
}

float LfoShape::evaluate (const std::vector<LfoPoint>& pts, float x)
{
    for (size_t i = 1; i < pts.size(); ++i)
    {
        auto& a = pts[i - 1];
        auto& b = pts[i];
        if (x > b.x)
            continue;

        const float span = b.x - a.x;
        float t = span > 1.0e-6f ? (x - a.x) / span : 1.0f;
        if (std::abs (a.curve) > 0.01f)
        {
            const float k = a.curve * 8.0f;
            t = (1.0f - std::exp (-k * t)) / (1.0f - std::exp (-k));
        }
        return a.y + (b.y - a.y) * t;
    }
    return pts.back().y;
}

void LfoShape::render (const std::vector<LfoPoint>& pts)
{
    for (int i = 0; i < size; ++i)
        table[(size_t) i].store (evaluate (pts, (float) i / (float) (size - 1)), std::memory_order_relaxed);
}

float LfoShape::read (double phase) const
{
    const auto index = (size_t) jlimit (0, size - 1, (int) (phase * size));
    return table[index].load (std::memory_order_relaxed);
}

//==============================================================================
// Parameters

const juce::StringArray ReeseAudioProcessor::waveNames { "Saw", "Square", "Triangle", "Sine" };
const juce::StringArray ReeseAudioProcessor::rateNames { "2 bars", "1 bar", "1/2", "1/4", "3/16", "1/8", "1/8T", "1/16", "1/32" };
static const double rateBeats[] = { 8.0, 4.0, 2.0, 1.0, 0.75, 0.5, 1.0 / 3.0, 0.25, 0.125 };

// Traced from the reference: a hit on the downbeat and four soft waves roughly every 3/16
const char* const ReeseAudioProcessor::defaultShape =
    "0,0.95,0.5;0.035,0.12,0;0.095,0.22,0;0.177,0.92,0.15;0.24,0.42,0.2;0.33,0.17,0;0.385,0.84,-0.1;0.445,0.3,0.3;"
    "0.5,0.14,0;0.573,0.73,-0.1;0.64,0.23,0;0.7,0.3,-0.15;0.78,0.92,0.1;0.885,0.2,0.2;1,0.03,0";

static const std::pair<const char*, const char*> shapePresets[] = {
    { "Reference", ReeseAudioProcessor::defaultShape },
    { "Ramp down", "0,1,0.4;1,0,0" },
    { "Wobble",    "0,0,-0.35;0.25,0.5,0.35;0.5,1,-0.35;0.75,0.5,0.35;1,0,0" },
    { "Gate x4",   "0,1,0;0.125,1,0;0.125,0,0;0.25,0,0;0.25,1,0;0.375,1,0;0.375,0,0;0.5,0,0;"
                   "0.5,1,0;0.625,1,0;0.625,0,0;0.75,0,0;0.75,1,0;0.875,1,0;0.875,0,0;1,0,0" },
};

APVTS::ParameterLayout ReeseAudioProcessor::createLayout()
{
    APVTS::ParameterLayout layout;

    auto knob = [&] (const char* id, const char* name, float lo, float hi, float def, float step = 0.01f, float centre = 0.0f)
    {
        juce::NormalisableRange<float> range (lo, hi, step);
        if (centre > 0.0f)
            range.setSkewForCentre (centre);
        layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, range, def));
    };
    auto choice = [&] (const char* id, const char* name, const juce::StringArray& items, int def)
    {
        layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def));
    };

    choice ("waveA", "Osc A Wave", waveNames, 0);
    choice ("waveB", "Osc B Wave", waveNames, 0);
    knob ("semiB",  "Osc B Semi", -24, 24, 12, 1);
    knob ("mix",    "Osc Mix A/B", 0, 1, 0.6f);
    knob ("unison", "Unison", 1, maxUnison, 7, 1);
    knob ("detune", "Detune", 0, 100, 22, 0.1f, 25);
    knob ("drift",  "Drift", 0, 4, 1.2f, 0.01f, 1);
    knob ("sub",    "Sub", 0, 1, 0);

    knob ("cutoff", "Cutoff", 30, 8000, 118, 1, 400);
    knob ("reso",   "Resonance", 0, 1, 0.34f);
    knob ("lfoAmt", "LFO Amount", -6, 6, 2.34f);
    knob ("drive",  "Drive", 0, 1, 0.5f);
    choice ("rate", "LFO Rate", rateNames, 1);
    choice ("trig", "LFO Trigger", { "Note", "Host" }, 0);

    knob ("air",    "Air", 0, 1, 0.67f);
    knob ("phaser", "Phaser", 0, 1, 0.43f);
    knob ("soft",   "Soft", 0, 1, 0.1f);
    knob ("width",  "Width", 0, 1, 0.15f);

    knob ("pitchAmt",  "Pitch Env", -24, 24, -3, 0.1f);
    knob ("pitchTime", "Pitch Time", 10, 1000, 300, 1, 200);
    knob ("glide",     "Glide", 0, 500, 0, 1, 100);
    knob ("attack",    "Attack", 1, 1000, 3, 1, 100);
    knob ("decay",     "Decay", 1, 2000, 300, 1, 300);
    knob ("sustain",   "Sustain", 0, 1, 1);
    knob ("release",   "Release", 5, 3000, 40, 1, 300);
    knob ("output",    "Output", -24, 6, -6, 0.1f);
    return layout;
}

ReeseAudioProcessor::ReeseAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    heldNotes.reserve (128);

    // fixed seed: every DAW render is identical
    juce::Random random (174);
    for (auto& osc : phases)
        for (auto& p : osc)
            p = random.nextFloat();

    setLfoPoints (LfoShape::parse (defaultShape));
}

bool ReeseAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

//==============================================================================
// Sound

void ReeseAudioProcessor::prepareToPlay (double sampleRate, int)
{
    osRate = sampleRate * oversampling;
    ampEnv.setSampleRate (osRate);
    ampEnv.reset();
    heldNotes.clear();
    heldScreenKeys = {};
    pitchEnv = lfoValue = 0;
    controlCounter = 0;

    static const float butterworthQ[] = { 0.5098f, 0.6013f, 0.9f, 2.5629f };
    for (auto& ch : channels)
    {
        ch = {};
        ch.airHp.set (700.0f, (float) osRate, 0.7f);
        ch.airHp2.set (900.0f, (float) osRate, 0.5f);
        ch.airLp.set (juce::jmin (7500.0f, (float) sampleRate * 0.4f), (float) osRate, 0.5f);
        ch.airTilt.set (juce::jmin (7000.0f, (float) sampleRate * 0.4f), (float) osRate, 0.5f);
        ch.dc.set (40.0f, (float) osRate, 0.8f);
        for (size_t i = 0; i < 4; ++i)
            ch.decimate[i].set ((float) sampleRate * 0.41f, (float) osRate, butterworthQ[i]);
    }
    sideHp.reset();
    sideHp.set (180.0f, (float) osRate, 0.7f);
}

void ReeseAudioProcessor::handleMidi (const juce::MidiMessage& m)
{
    if (m.isNoteOn())
    {
        const bool legato = ! heldNotes.empty();
        heldNotes.erase (std::remove (heldNotes.begin(), heldNotes.end(), m.getNoteNumber()), heldNotes.end());
        heldNotes.push_back (m.getNoteNumber());

        targetNote = (float) m.getNoteNumber();
        if (! legato)
            currentNote = targetNote;

        velocity = 0.4f + 0.6f * m.getFloatVelocity();
        pitchEnv = 1.0f;
        lfoPhase = 0.0;
        controlCounter = 0;
        ampEnv.noteOn();
    }
    else if (m.isNoteOff())
    {
        heldNotes.erase (std::remove (heldNotes.begin(), heldNotes.end(), m.getNoteNumber()), heldNotes.end());
        if (heldNotes.empty())
            ampEnv.noteOff();
        else
            targetNote = (float) heldNotes.back();
    }
    else if (m.isPitchWheel())
    {
        bend = 2.0f * (float) (m.getPitchWheelValue() - 8192) / 8192.0f;
    }
    else if (m.isAllNotesOff() || m.isAllSoundOff())
    {
        heldNotes.clear();
        ampEnv.noteOff();
    }
}

void ReeseAudioProcessor::updateControl()
{
    const float rate = (float) osRate;
    const float dt = (float) controlInterval / rate;

    const float glide = value ("glide") * 0.001f;
    currentNote = glide > 0.0f ? targetNote + (currentNote - targetNote) * std::exp (-4.0f * dt / glide) : targetNote;
    pitchEnv *= std::exp (-4.0f * dt / (value ("pitchTime") * 0.001f));

    const float note = currentNote + bend + pitchEnv * value ("pitchAmt");
    const float hz = 440.0f * std::exp2 ((note - 69.0f) / 12.0f);

    // Drift: the oscillators wander in pitch independently of each other, B leads the line
    driftTime += dt;
    auto wave = [this] (double freq, double offset) { return (float) std::sin (juce::MathConstants<double>::twoPi * (freq * driftTime + offset)); };
    const float drift = value ("drift");
    const float hzA = hz * std::exp2 (0.4f * drift * wave (0.61, 0.3) / 12.0f);
    const float hzB = hz * std::exp2 ((value ("semiB") + 0.6f * drift * (wave (1.27, 0.0) + 0.7f * wave (2.03, 0.4))) / 12.0f);

    c.waveA = (int) value ("waveA");
    c.waveB = (int) value ("waveB");
    c.unison = (int) value ("unison");
    c.subInc = hz / rate;

    const float detune = value ("detune");
    const float norm = 1.0f / std::sqrt ((float) c.unison);
    for (int i = 0; i < c.unison; ++i)
    {
        const auto u = (size_t) i;
        const float spread = c.unison > 1 ? 2.0f * (float) i / (float) (c.unison - 1) - 1.0f : 0.0f;
        // B is detuned slightly differently from A, otherwise the beating sounds mechanical
        c.inc[0][u] = juce::jmin (0.45f, hzA * std::exp2 (( spread * detune + 0.13f * detune) / 1200.0f) / rate);
        c.inc[1][u] = juce::jmin (0.45f, hzB * std::exp2 ((-spread * detune * 0.83f - 0.21f * detune) / 1200.0f) / rate);
        const float pan = spread * ((i & 1) != 0 ? -1.0f : 1.0f);
        c.panL[u] = norm * (1.0f - 0.7f * pan);
        c.panR[u] = norm * (1.0f + 0.7f * pan);
    }

    const float mix = value ("mix");
    c.levelA = std::cos (mix * juce::MathConstants<float>::halfPi);
    c.levelB = std::sin (mix * juce::MathConstants<float>::halfPi);
    c.sub = value ("sub");
    c.phaser = value ("phaser");
    c.width = 2.0f * value ("width");
    c.output = juce::Decibels::decibelsToGain (value ("output"));

    // 3 ms smoothing removes clicks on vertical parts of the shape
    lfoValue += (shape.read (lfoPhase) - lfoValue) * (1.0f - std::exp (-dt / 0.003f));

    const float cutoff = jlimit (20.0f, 18000.0f, value ("cutoff") * std::exp2 (value ("lfoAmt") * lfoValue));
    const float q = 0.6f + 5.0f * value ("reso") * value ("reso");
    const float drive = value ("drive");
    c.drive = 1.0f + 9.0f * drive * drive;
    c.air = value ("air") * value ("air") * lfoValue * lfoValue;

    const float softHz = 18000.0f * std::pow (0.2f, value ("soft"));
    for (auto& ch : channels)
    {
        ch.body1.set (cutoff, rate, 0.6f);
        ch.body2.set (cutoff, rate, q);
        ch.soft1.set (softHz, rate, 0.54f);
        ch.soft2.set (softHz, rate, 1.31f);
    }

    const float phaserHz = 420.0f * std::exp2 (0.8f * wave (0.37, 0.0) + 1.2f * lfoValue);
    const float t = std::tan (juce::MathConstants<float>::pi * phaserHz / rate);
    c.allpass = (t - 1.0f) / (t + 1.0f);
}

static float polyBlep (float phase, float inc)
{
    if (phase < inc)        { const float t = phase / inc;          return t + t - t * t - 1.0f; }
    if (phase > 1.0f - inc) { const float t = (phase - 1.0f) / inc; return t * t + t + t + 1.0f; }
    return 0.0f;
}

float ReeseAudioProcessor::oscillator (int wave, float& phase, float inc) const
{
    phase += inc;
    if (phase >= 1.0f)
        phase -= 1.0f;

    switch (wave)
    {
        case 0:  return 2.0f * phase - 1.0f - polyBlep (phase, inc);
        case 1:  return (phase < 0.5f ? 1.0f : -1.0f) + polyBlep (phase, inc)
                        - polyBlep (phase < 0.5f ? phase + 0.5f : phase - 0.5f, inc);
        case 2:  return 1.0f - 4.0f * std::abs (phase - 0.5f);
        default: return std::sin (juce::MathConstants<float>::twoPi * phase);
    }
}

void ReeseAudioProcessor::render (float* left, float* right, int numSamples)
{
    float* const out[] = { left, right };

    for (int n = 0; n < numSamples; ++n)
    {
        const float noise = airNoise.nextFloat() * 2.0f - 1.0f;

        for (int os = 0; os < oversampling; ++os)
        {
            if (--controlCounter <= 0)
            {
                controlCounter = controlInterval;
                updateControl();
            }

            lfoPhase += lfoIncrement;
            if (lfoPhase >= 1.0)
                lfoPhase -= std::floor (lfoPhase);

            float in[2] = { 0, 0 };
            for (size_t u = 0; u < (size_t) c.unison; ++u)
            {
                const float s = c.levelA * oscillator (c.waveA, phases[0][u], c.inc[0][u])
                              + c.levelB * oscillator (c.waveB, phases[1][u], c.inc[1][u]);
                in[0] += s * c.panL[u];
                in[1] += s * c.panR[u];
            }
            const float sub = c.sub * oscillator (3, subPhase, c.subInc);
            const float env = ampEnv.getNextSample() * velocity;

            float wet[2];
            for (size_t i = 0; i < 2; ++i)
            {
                auto& ch = channels[i];

                // body: 24 dB/oct low-pass, then saturation of the filtered signal
                const float body = std::tanh (c.drive * (ch.body2.lp (ch.body1.lp (in[i])) + sub) * 0.7f);

                // air: overdriven saw highs + noise that breathes with the bass wave;
                // the same LFO drives the level of this layer
                ch.airTilt.process (ch.airHp.hp (std::tanh (2.5f * in[i])));
                ch.airLp.process (ch.airHp2.hp (noise * (0.4f + std::abs (body))));
                const float air = (6.6f * ch.airTilt.band + 1.2f * ch.airLp.low) * c.air;

                float x = body + air;
                float a = x;
                for (auto& z : ch.ap)
                {
                    const float y = c.allpass * a + z;
                    z = a - c.allpass * y;
                    a = y;
                }
                x += 0.5f * c.phaser * (a - x);
                wet[i] = ch.soft2.lp (ch.soft1.lp (x)) * env;
            }

            const float mid = 0.5f * (wet[0] + wet[1]);
            const float side = sideHp.hp (0.5f * (wet[0] - wet[1])) * c.width; // lows are always mono

            for (size_t i = 0; i < 2; ++i)
            {
                auto& ch = channels[i];
                float y = std::tanh (1.4f * ch.dc.hp (i == 0 ? mid + side : mid - side)) * c.output;
                for (auto& f : ch.decimate)
                    y = f.lp (y);
                if (os == oversampling - 1)
                    out[i][n] = y;
            }
        }
    }
}

void ReeseAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    if (buffer.getNumChannels() < 2)
        return;

    const double beats = rateBeats[(size_t) value ("rate")];

    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto hostBpm = pos->getBpm(); hostBpm && *hostBpm > 0.0)
                bpm = *hostBpm;
            if (value ("trig") > 0.5f && pos->getIsPlaying())
                if (auto ppq = pos->getPpqPosition())
                    lfoPhase = *ppq / beats - std::floor (*ppq / beats);
        }

    lfoIncrement = bpm / 60.0 / beats / osRate;

    // setParameters recalculates the rate of a running release, so call it only on change
    const std::array<float, 4> amp { value ("attack") * 0.001f, value ("decay") * 0.001f, value ("sustain"), value ("release") * 0.001f };
    if (amp != ampSettings)
    {
        ampSettings = amp;
        ampEnv.setParameters ({ amp[0], amp[1], amp[2], amp[3] });
    }

    auto play = [&] (const juce::MidiMessage& message)
    {
        const double phase = lfoPhase;
        handleMidi (message);
        if (value ("trig") > 0.5f)
            lfoPhase = phase;
    };

    // released keys first, then pressed ones: dragging across the keys sounds the same in both directions
    for (const bool down : { false, true })
        for (size_t i = 0; i < screenKeys.size(); ++i)
            if (screenKeys[i].load (std::memory_order_relaxed) == down && heldScreenKeys[i] != down)
            {
                heldScreenKeys[i] = down;
                play (down ? juce::MidiMessage::noteOn (1, (int) i, 1.0f) : juce::MidiMessage::noteOff (1, (int) i));
            }

    int position = 0;
    auto renderTo = [&] (int end)
    {
        if (end > position)
            render (buffer.getWritePointer (0, position), buffer.getWritePointer (1, position), end - position);
        position = juce::jmax (position, end);
    };

    for (const auto event : midi)
    {
        renderTo (juce::jmin (event.samplePosition, buffer.getNumSamples()));
        play (event.getMessage());
    }
    renderTo (buffer.getNumSamples());
    midi.clear();

    playhead.store ((float) lfoPhase);
}

//==============================================================================
// State

void ReeseAudioProcessor::setLfoPoints (const std::vector<LfoPoint>& newPoints)
{
    const juce::ScopedLock lock (pointsLock);
    points = newPoints;
    shape.render (points);
}

std::vector<LfoPoint> ReeseAudioProcessor::getLfoPoints() const
{
    const juce::ScopedLock lock (pointsLock);
    return points;
}

void ReeseAudioProcessor::getStateInformation (juce::MemoryBlock& data)
{
    auto state = apvts.copyState();
    state.setProperty ("lfoShape", LfoShape::toString (getLfoPoints()), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, data);
}

void ReeseAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    if (state.hasProperty ("lfoShape"))
        setLfoPoints (LfoShape::parse (state["lfoShape"].toString()));
    apvts.replaceState (state);
}

//==============================================================================
// Interface

namespace theme
{
    const juce::Colour background { 0xff14161c }, panel { 0xff1d2029 }, line { 0xff2d3240 },
                       text { 0xffd9deea }, dim { 0xff8d95a8 }, accent { 0xff5ce0c0 };
}

struct ReeseLookAndFeel : juce::LookAndFeel_V4
{
    ReeseLookAndFeel()
    {
        setColour (juce::Slider::textBoxTextColourId, theme::text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::ComboBox::backgroundColourId, theme::background);
        setColour (juce::ComboBox::outlineColourId, theme::line);
        setColour (juce::ComboBox::textColourId, theme::text);
        setColour (juce::ComboBox::arrowColourId, theme::accent);
        setColour (juce::PopupMenu::backgroundColourId, theme::panel);
        setColour (juce::PopupMenu::textColourId, theme::text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, theme::accent);
        setColour (juce::PopupMenu::highlightedTextColourId, theme::background);
        setColour (juce::Label::textColourId, theme::dim);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s) override
    {
        const auto area = juce::Rectangle<int> (x, y, w, h).toFloat();
        const auto centre = area.getCentre();
        const float r = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f - 4.0f;
        const float angle = start + pos * (end - start);
        const float zero = start + (float) s.valueToProportionOfLength (jlimit (s.getMinimum(), s.getMaximum(), 0.0)) * (end - start);
        const juce::PathStrokeType stroke (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        juce::Path track, fill;
        track.addCentredArc (centre.x, centre.y, r, r, 0, start, end, true);
        fill.addCentredArc (centre.x, centre.y, r, r, 0, juce::jmin (zero, angle), juce::jmax (zero, angle), true);
        g.setColour (theme::line);
        g.strokePath (track, stroke);
        g.setColour (theme::accent);
        g.strokePath (fill, stroke);

        g.setColour (theme::text);
        g.drawLine ({ centre.getPointOnCircumference (r * 0.35f, angle), centre.getPointOnCircumference (r * 0.75f, angle) }, 2.5f);
    }
};

// Double-click: add/remove a point, right-click: remove,
// drag a point: move it (Shift: snap to grid), drag a line: bend it
class LfoEditor : public juce::Component, private juce::Timer
{
public:
    explicit LfoEditor (ReeseAudioProcessor& p) : processor (p), points (p.getLfoPoints())
    {
        setTitle ("LFO shape");
        startTimerHz (30);
    }

    void setPoints (std::vector<LfoPoint> p) { points = std::move (p); commit(); }

    void paint (juce::Graphics& g) override
    {
        const auto area = plot();
        g.setColour (theme::background);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);

        for (int i = 0; i <= gridX; ++i)
        {
            g.setColour (theme::line.withAlpha (i % 4 == 0 ? 1.0f : 0.45f));
            g.drawVerticalLine (juce::roundToInt (area.getX() + area.getWidth() * (float) i / gridX), area.getY(), area.getBottom());
        }
        g.setColour (theme::line.withAlpha (0.45f));
        for (int i = 0; i <= gridY; ++i)
            g.drawHorizontalLine (juce::roundToInt (area.getY() + area.getHeight() * (float) i / gridY), area.getX(), area.getRight());

        juce::Path curve;
        curve.startNewSubPath (toScreen (points.front().x, points.front().y));
        for (size_t i = 1; i < points.size(); ++i)
            for (int step = 1; step <= 24; ++step)
            {
                const float x = points[i - 1].x + (points[i].x - points[i - 1].x) * (float) step / 24.0f;
                const std::vector<LfoPoint> segment { points[i - 1], points[i] };
                curve.lineTo (toScreen (x, step == 24 ? points[i].y : LfoShape::evaluate (segment, x)));
            }

        auto fill = curve;
        fill.lineTo (area.getBottomRight());
        fill.lineTo (area.getBottomLeft());
        fill.closeSubPath();
        g.setGradientFill ({ theme::accent.withAlpha (0.35f), 0, area.getY(), theme::accent.withAlpha (0.03f), 0, area.getBottom(), false });
        g.fillPath (fill);
        g.setColour (theme::accent);
        g.strokePath (curve, juce::PathStrokeType (2.0f));

        for (int i = 0; i < (int) points.size(); ++i)
        {
            const auto dot = juce::Rectangle<float> (i == dragged ? 13.0f : 9.0f, i == dragged ? 13.0f : 9.0f)
                                 .withCentre (toScreen (points[(size_t) i].x, points[(size_t) i].y));
            g.setColour (theme::background);
            g.fillEllipse (dot);
            g.setColour (theme::text);
            g.drawEllipse (dot, 2.0f);
        }

        g.setColour (theme::text.withAlpha (0.6f));
        const float px = area.getX() + processor.playhead.load() * area.getWidth();
        g.drawLine (px, area.getY(), px, area.getBottom(), 1.0f);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragged = pointAt (e.position);
        segment = -1;

        if (e.mods.isPopupMenu())
        {
            removePoint (dragged);
            dragged = -1;
        }
        else if (dragged < 0)
        {
            const float x = fromScreen (e.position).x;
            for (int i = 0; i + 1 < (int) points.size(); ++i)
                if (x >= points[(size_t) i].x && x < points[(size_t) i + 1].x)
                    segment = i;
            if (segment >= 0)
                startCurve = points[(size_t) segment].curve;
        }
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragged >= 0)
        {
            auto pos = fromScreen (e.position);
            if (e.mods.isShiftDown())
                pos = { std::round (pos.x * gridX) / gridX, std::round (pos.y * gridY) / gridY };

            const auto i = (size_t) dragged;
            points[i].y = pos.y;
            if (i > 0 && i + 1 < points.size())
                points[i].x = jlimit (points[i - 1].x, points[i + 1].x, pos.x);
            commit();
        }
        else if (segment >= 0)
        {
            const auto i = (size_t) segment;
            const float direction = points[i + 1].y >= points[i].y ? 1.0f : -1.0f;
            points[i].curve = jlimit (-1.0f, 1.0f, startCurve - direction * (float) e.getDistanceFromDragStartY() / 120.0f);
            commit();
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        dragged = segment = -1;
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (const int hit = pointAt (e.position); hit >= 0)
        {
            removePoint (hit);
        }
        else if (points.size() < 128)
        {
            const auto pos = fromScreen (e.position);
            const auto at = std::upper_bound (points.begin(), points.end() - 1, pos.x, [] (float x, auto& p) { return x < p.x; });
            dragged = (int) std::distance (points.begin(), at);
            points.insert (at, { pos.x, pos.y, 0.0f });
            segment = -1;
            commit();
        }
    }

private:
    static constexpr int gridX = 16, gridY = 8;

    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (12.0f); }

    juce::Point<float> toScreen (float x, float y) const
    {
        const auto a = plot();
        return { a.getX() + x * a.getWidth(), a.getBottom() - y * a.getHeight() };
    }

    juce::Point<float> fromScreen (juce::Point<float> p) const
    {
        const auto a = plot();
        return { jlimit (0.0f, 1.0f, (p.x - a.getX()) / a.getWidth()), jlimit (0.0f, 1.0f, (a.getBottom() - p.y) / a.getHeight()) };
    }

    int pointAt (juce::Point<float> pos) const
    {
        int best = -1;
        float bestDistance = 11.0f;
        for (int i = 0; i < (int) points.size(); ++i)
            if (const float d = pos.getDistanceFrom (toScreen (points[(size_t) i].x, points[(size_t) i].y)); d < bestDistance)
            {
                best = i;
                bestDistance = d;
            }
        return best;
    }

    void removePoint (int i)
    {
        if (i <= 0 || i + 1 >= (int) points.size()) // the edge points hold the shape
            return;
        points.erase (points.begin() + i);
        dragged = segment = -1;
        commit();
    }

    void commit()
    {
        processor.setLfoPoints (points);
        processor.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
        repaint();
    }

    void timerCallback() override
    {
        if (dragged < 0 && segment < 0)
            points = processor.getLfoPoints(); // a project or preset may have loaded while the window was open
        repaint();
    }

    ReeseAudioProcessor& processor;
    std::vector<LfoPoint> points;
    int dragged = -1, segment = -1;
    float startCurve = 0;
};

class ReeseEditor : public juce::AudioProcessorEditor, private juce::MidiKeyboardState::Listener
{
public:
    explicit ReeseEditor (ReeseAudioProcessor& p) : AudioProcessorEditor (p), reese (p), lfo (p)
    {
        setLookAndFeel (&look);
        addAndMakeVisible (lfo);

        for (auto& preset : shapePresets)
            shapes.addItem (preset.first, shapes.getNumItems() + 1);
        shapes.setTextWhenNothingSelected ("Shape...");
        shapes.setTitle ("LFO shape preset");
        shapes.onChange = [this]
        {
            if (const int i = shapes.getSelectedItemIndex(); i >= 0)
                lfo.setPoints (LfoShape::parse (shapePresets[i].second));
            shapes.setSelectedId (0, juce::dontSendNotification);
        };
        addAndMakeVisible (shapes);

        for (auto* id : { "rate", "trig", "waveA", "waveB" })
        {
            auto* box = combos.add (new juce::ComboBox());
            auto* param = p.apvts.getParameter (id);
            box->addItemList (dynamic_cast<juce::AudioParameterChoice*> (param)->choices, 1);
            box->setTitle (param->getName (64));
            addAndMakeVisible (box);
            comboLinks.add (new APVTS::ComboBoxAttachment (p.apvts, id, *box));
        }

        for (auto& section : sections)
            for (auto* id : section.ids)
            {
                auto* knob = knobs.add (new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow));
                auto* param = p.apvts.getParameter (id);
                knob->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                knob->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 16);
                knob->setTitle (param->getName (64));
                addAndMakeVisible (knob);
                knobLinks.add (new APVTS::SliderAttachment (p.apvts, id, *knob));
                knob->setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));

                auto* label = labels.add (new juce::Label ({}, param->getName (64)));
                label->setJustificationType (juce::Justification::centred);
                label->setInterceptsMouseClicks (false, false);
                addAndMakeVisible (label);
            }

        // a DAW has its own keyboard
        if (p.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
        {
            keyState.addListener (this);
            keyboard.setAvailableRange (24, 84);
            keyboard.setKeyWidth (25.44f); // 36 white keys fill the width, no scrolling needed
            keyboard.setScrollButtonsVisible (false);
            keyboard.setKeyPressBaseOctave (2);    // computer key A = note 24, T = F# of the reference
            keyboard.setTitle ("Keyboard");
            keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, theme::accent);
            keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, theme::accent.withAlpha (0.4f));
            addAndMakeVisible (keyboard);
        }

        setSize (940, keyboard.isVisible() ? 730 : 640);
    }

    ~ReeseEditor() override
    {
        keyState.allNotesOff (0); // otherwise a note held while the window closes would hang
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::background);
        for (auto& s : sections)
        {
            g.setColour (theme::panel);
            g.fillRoundedRectangle (s.bounds.toFloat(), 8.0f);
            g.setColour (theme::accent);
            g.setFont (14.0f);
            g.drawText (s.title, s.bounds.withHeight (28).withTrimmedLeft (14), juce::Justification::centredLeft);
        }
        g.setColour (theme::dim);
        g.setFont (13.0f);
        g.drawText ("Double-click: add/remove point   |   Drag line: bend   |   Shift: snap to grid",
                    16, 10, 520, 26, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12);
        auto top = area.removeFromTop (26);
        for (auto* box : { static_cast<juce::ComboBox*> (combos[1]), static_cast<juce::ComboBox*> (combos[0]), &shapes })
        {
            box->setBounds (top.removeFromRight (110));
            top.removeFromRight (8);
        }
        area.removeFromTop (8);
        if (keyboard.isVisible())
        {
            keyboard.setBounds (area.removeFromBottom (80));
            area.removeFromBottom (10);
        }
        lfo.setBounds (area.removeFromTop (230));
        area.removeFromTop (10);

        const int rowHeight = (area.getHeight() - 10) / 2;
        auto row1 = area.removeFromTop (rowHeight);
        area.removeFromTop (10);
        sections[0].bounds = row1.removeFromLeft (520);
        row1.removeFromLeft (10);
        sections[1].bounds = row1;
        sections[2].bounds = area.removeFromLeft (330);
        area.removeFromLeft (10);
        sections[3].bounds = area;

        auto waves = sections[0].bounds.withHeight (30).withTrimmedLeft (70).reduced (0, 4);
        combos[2]->setBounds (waves.removeFromLeft (110));
        waves.removeFromLeft (8);
        combos[3]->setBounds (waves.removeFromLeft (110));

        int k = 0;
        for (auto& s : sections)
        {
            auto inner = s.bounds.withTrimmedTop (32).reduced (6, 4);
            const int width = inner.getWidth() / (int) s.ids.size();
            for (size_t i = 0; i < s.ids.size(); ++i, ++k)
            {
                auto cell = inner.removeFromLeft (width);
                labels[k]->setBounds (cell.removeFromTop (20));
                knobs[k]->setBounds (cell);
            }
        }
    }

private:
    void handleNoteOn (juce::MidiKeyboardState*, int, int note, float) override  { reese.screenKeys[(size_t) note] = true; }
    void handleNoteOff (juce::MidiKeyboardState*, int, int note, float) override { reese.screenKeys[(size_t) note] = false; }

    struct Section { const char* title; std::vector<const char*> ids; juce::Rectangle<int> bounds; };

    std::array<Section, 4> sections { {
        { "OSC",    { "semiB", "mix", "unison", "detune", "drift", "sub" }, {} },
        { "FILTER", { "cutoff", "reso", "lfoAmt", "drive" }, {} },
        { "TONE",   { "air", "phaser", "soft", "width" }, {} },
        { "AMP / PITCH", { "attack", "decay", "sustain", "release", "pitchAmt", "pitchTime", "glide", "output" }, {} },
    } };

    ReeseAudioProcessor& reese;
    ReeseLookAndFeel look;
    LfoEditor lfo;
    juce::MidiKeyboardState keyState;
    juce::MidiKeyboardComponent keyboard { keyState, juce::MidiKeyboardComponent::horizontalKeyboard };
    juce::ComboBox shapes;
    juce::OwnedArray<juce::ComboBox> combos;
    juce::OwnedArray<juce::Slider> knobs;
    juce::OwnedArray<juce::Label> labels;
    juce::OwnedArray<APVTS::ComboBoxAttachment> comboLinks;
    juce::OwnedArray<APVTS::SliderAttachment> knobLinks;
};

juce::AudioProcessorEditor* ReeseAudioProcessor::createEditor() { return new ReeseEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ReeseAudioProcessor(); }
