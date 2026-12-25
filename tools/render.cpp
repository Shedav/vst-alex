// Renders the plugin to WAV without a DAW:
//   render out.wav [midi=part.mid] [ui=window.png] [bpm=174] [param=value ...]
// Without midi it plays note 30 (F#, 46 Hz) on every bar, starting together with Untitled2.
#include "../Source/PluginProcessor.h"
#include <iostream>

struct Transport : juce::AudioPlayHead
{
    double bpm = 174.0, ppq = 0.0;

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm (bpm);
        info.setPpqPosition (ppq);
        info.setIsPlaying (true);
        return info;
    }
};

static int fail (const juce::String& message)
{
    std::cerr << message << std::endl;
    return 1;
}

int main (int argc, char** argv)
{
    if (argc < 2)
        return fail ("render out.wav [midi=part.mid] [ui=window.png] [bpm=174] [param=value ...]");

    juce::ScopedJuceInitialiser_GUI gui;
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    constexpr double sampleRate = 44100.0, start = 0.2066, length = 5.7; // timing of Untitled2
    constexpr int blockSize = 441;

    ReeseAudioProcessor processor;
    Transport transport;
    juce::String midiPath, uiPath;

    for (int i = 2; i < argc; ++i)
    {
        const juce::String arg (argv[i]);
        const auto key = arg.upToFirstOccurrenceOf ("=", false, false);
        const auto val = arg.fromFirstOccurrenceOf ("=", false, false);

        if (key == "midi")      midiPath = val;
        else if (key == "ui")   uiPath = val;
        else if (key == "bpm")  transport.bpm = juce::jmax (1.0, val.getDoubleValue());
        else if (auto* p = processor.apvts.getParameter (key))
            p->setValueNotifyingHost (p->convertTo0to1 (val.getFloatValue()));
        else
            return fail ("Unknown parameter: " + arg);
    }

    const double beat = 60.0 / transport.bpm;
    juce::MidiMessageSequence notes; // time in beats
    if (midiPath.isNotEmpty())
    {
        juce::FileInputStream in (cwd.getChildFile (midiPath));
        juce::MidiFile file;
        if (! in.openedOk() || ! file.readFrom (in) || file.getTimeFormat() <= 0)
            return fail ("Cannot read MIDI: " + midiPath);
        for (int t = 0; t < file.getNumTracks(); ++t)
            notes.addSequence (*file.getTrack (t), 0.0);
        for (auto* e : notes)
            e->message.setTimeStamp (e->message.getTimeStamp() / file.getTimeFormat());
    }
    else
    {
        for (int bar = 0; bar < 4; ++bar)
        {
            notes.addEvent (juce::MidiMessage::noteOn (1, 30, 1.0f), bar * 4.0);
            notes.addEvent (juce::MidiMessage::noteOff (1, 30), bar * 4.0 + (bar == 3 ? 3.7 : 3.95));
        }
    }

    processor.setPlayHead (&transport);
    processor.setPlayConfigDetails (0, 2, sampleRate, blockSize);
    processor.prepareToPlay (sampleRate, blockSize);

    const int total = (int) (sampleRate * (midiPath.isEmpty() ? length : start + notes.getEndTime() * beat + 0.5));
    juce::AudioBuffer<float> out (2, total);
    for (int pos = 0; pos < total; pos += blockSize)
    {
        const int n = juce::jmin (blockSize, total - pos);
        juce::AudioBuffer<float> block (out.getArrayOfWritePointers(), 2, pos, n);
        juce::MidiBuffer midi;
        for (auto* e : notes)
            if (const int at = (int) ((start + e->message.getTimeStamp() * beat) * sampleRate); at >= pos && at < pos + n)
                midi.addEvent (e->message, at - pos);
        transport.ppq = (pos / sampleRate - start) / beat;
        processor.processBlock (block, midi);
    }

    const auto wav = cwd.getChildFile (argv[1]);
    wav.getParentDirectory().createDirectory();
    wav.deleteFile();
    auto stream = std::make_unique<juce::FileOutputStream> (wav);
    if (! stream->openedOk())
        return fail ("Cannot write " + wav.getFullPathName());
    std::unique_ptr<juce::AudioFormatWriter> writer (juce::WavAudioFormat().createWriterFor (stream.get(), sampleRate, 2, 24, {}, 0));
    if (writer == nullptr)
        return fail ("Cannot create WAV writer");
    stream.release(); // the writer owns the stream from here on
    writer->writeFromAudioSampleBuffer (out, 0, total);

    if (uiPath.isNotEmpty())
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        const auto png = cwd.getChildFile (uiPath);
        png.deleteFile();
        juce::FileOutputStream image (png);
        juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), image);
    }
    return 0;
}
