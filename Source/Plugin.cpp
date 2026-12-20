#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <map>
using namespace juce;

static String T8 (const char* s) { return String::fromUTF8 (s); }

// 自己相関で基本周波数(Hz)を推定。失敗したら -1
static double detectHz (const float* x, int len, double sr)
{
    int N = 4096, s = (int) (len * 0.3);
    if (len < N + (int) (sr / 40)) { N = jmax (512, len / 2); s = 0; }
    const int minL = (int) (sr / 2000), maxL = jmin ((int) (sr / 50), N - 1);
    if (N < 64 || maxL <= minL + 1) return -1;
    double e0 = 0;
    for (int i = 0; i < N; ++i) e0 += (double) x[s + i] * x[s + i];
    if (e0 < 1e-4) return -1;
    std::vector<double> r ((size_t) maxL + 2, 0.0);
    double mx = 0;
    for (int l = minL; l <= maxL; ++l)
    {
        double a = 0, e = 0;
        for (int i = 0; i < N - l; ++i) { a += (double) x[s + i] * x[s + i + l]; e += (double) x[s + i + l] * x[s + i + l]; }
        r[(size_t) l] = a / std::sqrt (e0 * e + 1e-9);
        mx = jmax (mx, r[(size_t) l]);
    }
    if (mx < 0.5) return -1;
    for (int l = minL + 1; l < maxL; ++l)
        if (r[(size_t) l] > 0.9 * mx && r[(size_t) l] >= r[(size_t) l - 1] && r[(size_t) l] >= r[(size_t) l + 1])
            return sr / l;
    return -1;
}

//==============================================================================
class Mp3SamplerProcessor : public AudioProcessor, public ChangeBroadcaster
{
public:
    struct Entry { String file; int root; };

    Mp3SamplerProcessor()
        : AudioProcessor (BusesProperties().withOutput ("Output", AudioChannelSet::stereo(), true)),
          apvts (*this, nullptr, "STATE", makeLayout())
    {
        fm.registerBasicFormats();
        libDir = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Mp3Sampler").getChildFile ("library");
        libDir.createDirectory();
        scanLibrary();
        for (int i = 0; i < 16; ++i) synth.addVoice (new SamplerVoice());
        if (! library.isEmpty()) loadSound (library.getReference (0).file);
    }

    //---- ライブラリ操作（メッセージスレッドから呼ぶ）
    const Array<Entry>& getLibrary() const { return library; }
    String getCurrentFile() const { return currentFile; }
    File getLibraryDir() const { return libDir; }
    String getWildcard() { return fm.getWildcardForAllFormats(); }
    bool isAudioFile (const File& f) { return fm.findFormatForFileExtension (f.getFileExtension()) != nullptr; }

    int getCurrentRoot() const
    {
        for (auto& e : library) if (e.file == currentFile) return e.root;
        return 60;
    }

    String importFile (const File& src)
    {
        if (! isAudioFile (src)) return {};
        File dst = libDir.getChildFile (src.getFileName());
        int n = 1;
        while (dst.exists())
        {
            if (dst.getSize() == src.getSize()) { scanLibrary(); loadSound (dst.getFileName()); return dst.getFileName(); }
            dst = libDir.getChildFile (src.getFileNameWithoutExtension() + "_" + String (++n) + src.getFileExtension());
        }
        if (! src.copyFileTo (dst)) return {};
        scanLibrary();
        loadSound (dst.getFileName());
        return dst.getFileName();
    }

    bool loadSound (const String& file)
    {
        const Entry* en = nullptr;
        for (auto& e : library) if (e.file == file) en = &e;
        if (en == nullptr) return false;
        std::unique_ptr<AudioFormatReader> rd (fm.createReaderFor (libDir.getChildFile (file)));
        if (rd == nullptr) return false;
        BigInteger all; all.setRange (0, 128, true);
        ReferenceCountedObjectPtr<SamplerSound> s (new SamplerSound (File (file).getFileNameWithoutExtension(), *rd, all, en->root, 0.0, 0.1, 120.0));
        {
            const ScopedLock sl (lock);
            synth.clearSounds();
            synth.addSound (s);
            sound = s;
            currentFile = file;
        }
        apvts.state.setProperty ("sampleFile", file, nullptr);
        sendChangeMessage();
        return true;
    }

    void setCurrentRoot (int r)
    {
        for (auto& e : library) if (e.file == currentFile) e.root = jlimit (0, 127, r);
        saveIndex();
        loadSound (currentFile);
    }

    void deleteCurrent()
    {
        if (currentFile.isEmpty()) return;
        libDir.getChildFile (currentFile).deleteFile();
        {
            const ScopedLock sl (lock);
            synth.clearSounds();
            sound = nullptr;
            currentFile = {};
        }
        apvts.state.setProperty ("sampleFile", "", nullptr);
        scanLibrary();
        if (! library.isEmpty()) loadSound (library.getReference (0).file);
        else sendChangeMessage();
    }

    //---- AudioProcessor
    const String getName() const override { return "Mp3Sampler"; }
    void prepareToPlay (double sr, int) override { synth.setCurrentPlaybackSampleRate (sr); keyboardState.reset(); }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == AudioChannelSet::stereo(); }

    void processBlock (AudioBuffer<float>& buf, MidiBuffer& midi) override
    {
        ScopedNoDenormals nd;
        buf.clear();
        keyboardState.processNextMidiBuffer (midi, 0, buf.getNumSamples(), true);
        const ScopedLock sl (lock);
        if (sound != nullptr)
        {
            ADSR::Parameters ep;
            ep.attack = apvts.getRawParameterValue ("attack")->load();
            ep.decay = 0.0f; ep.sustain = 1.0f;
            ep.release = apvts.getRawParameterValue ("release")->load();
            sound->setEnvelopeParameters (ep);
        }
        synth.renderNextBlock (buf, midi, 0, buf.getNumSamples());
        buf.applyGain (apvts.getRawParameterValue ("gain")->load());
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 5.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}

    void getStateInformation (MemoryBlock& d) override
    {
        if (auto x = apvts.copyState().createXml()) copyXmlToBinary (*x, d);
    }
    void setStateInformation (const void* d, int n) override
    {
        if (auto x = getXmlFromBinary (d, n))
        {
            apvts.replaceState (ValueTree::fromXml (*x));
            String f = apvts.state.getProperty ("sampleFile").toString();
            if (f.isNotEmpty() && f != currentFile) loadSound (f);
        }
    }

    AudioProcessorValueTreeState apvts;
    MidiKeyboardState keyboardState;

private:
    static AudioProcessorValueTreeState::ParameterLayout makeLayout()
    {
        AudioProcessorValueTreeState::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> ("gain", "Gain", NormalisableRange<float> (0.0f, 2.0f, 0.01f), 0.8f));
        l.add (std::make_unique<AudioParameterFloat> ("attack", "Attack", NormalisableRange<float> (0.0f, 2.0f, 0.001f, 0.4f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> ("release", "Release", NormalisableRange<float> (0.0f, 5.0f, 0.001f, 0.4f), 0.1f));
        return l;
    }

    void scanLibrary()
    {
        std::map<String, int> roots;
        if (auto xml = parseXML (libDir.getChildFile ("index.xml")))
            for (auto* e : xml->getChildIterator())
                roots[e->getStringAttribute ("file")] = e->getIntAttribute ("root", -1);

        library.clear();
        auto files = libDir.findChildFiles (File::findFiles, false, fm.getWildcardForAllFormats());
        files.sort();
        bool changed = false;
        for (auto& f : files)
        {
            int root = roots.count (f.getFileName()) ? roots[f.getFileName()] : -1;
            if (root < 0) { root = detectRoot (f); changed = true; }
            library.add ({ f.getFileName(), root });
        }
        if (changed || (int) roots.size() != library.size()) saveIndex();
    }

    int detectRoot (const File& f)
    {
        std::unique_ptr<AudioFormatReader> rd (fm.createReaderFor (f));
        if (rd == nullptr || rd->lengthInSamples < 64) return 60;
        AudioBuffer<float> b ((int) rd->numChannels, (int) jmin<int64> (rd->lengthInSamples, 1 << 24));
        rd->read (&b, 0, b.getNumSamples(), 0, true, true);
        double hz = detectHz (b.getReadPointer (0), b.getNumSamples(), rd->sampleRate);
        return hz > 0 ? jlimit (0, 127, roundToInt (69.0 + 12.0 * std::log2 (hz / 440.0))) : 60;
    }

    void saveIndex()
    {
        XmlElement x ("Library");
        for (auto& e : library)
        {
            auto* c = x.createNewChildElement ("Sample");
            c->setAttribute ("file", e.file);
            c->setAttribute ("root", e.root);
        }
        x.writeTo (libDir.getChildFile ("index.xml"));
    }

    AudioFormatManager fm;
    Synthesiser synth;
    CriticalSection lock;
    ReferenceCountedObjectPtr<SamplerSound> sound;
    Array<Entry> library;
    File libDir;
    String currentFile;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Mp3SamplerProcessor)
};

//==============================================================================
class Mp3SamplerEditor : public AudioProcessorEditor, public FileDragAndDropTarget, public ChangeListener
{
public:
    using SA = AudioProcessorValueTreeState::SliderAttachment;

    explicit Mp3SamplerEditor (Mp3SamplerProcessor& p)
        : AudioProcessorEditor (&p), proc (p), keyboard (p.keyboardState, MidiKeyboardComponent::horizontalKeyboard)
    {
        addAndMakeVisible (box);
        addAndMakeVisible (loadBtn);  loadBtn.setButtonText (T8 ("mp3を読み込む…"));
        addAndMakeVisible (delBtn);   delBtn.setButtonText (T8 ("削除"));
        addAndMakeVisible (folderBtn); folderBtn.setButtonText (T8 ("保存フォルダ"));
        addAndMakeVisible (rootSlider);
        rootSlider.setSliderStyle (Slider::IncDecButtons);
        rootSlider.setTextBoxStyle (Slider::TextBoxLeft, false, 80, 24);
        rootSlider.setRange (0, 127, 1);
        rootSlider.textFromValueFunction = [] (double v) { return MidiMessage::getMidiNoteName ((int) v, true, true, 4) + "  (" + String ((int) v) + ")"; };
        addAndMakeVisible (rootLabel); rootLabel.setText (T8 ("元音源の音程"), dontSendNotification);
        addAndMakeVisible (status);   status.setJustificationType (Justification::centred);
        keyboard.setAvailableRange (36, 96);
        keyboard.setKeyWidth (18.0f);
        addAndMakeVisible (keyboard);

        const char* ids[] = { "gain", "attack", "release" };
        const char* labs[] = { "Gain", "Attack", "Release" };
        for (int i = 0; i < 3; ++i)
        {
            addAndMakeVisible (sl[i]);
            sl[i].setSliderStyle (Slider::LinearHorizontal);
            sl[i].setTextBoxStyle (Slider::TextBoxRight, false, 60, 20);
            addAndMakeVisible (lb[i]); lb[i].setText (labs[i], dontSendNotification);
            att[i] = std::make_unique<SA> (proc.apvts, ids[i], sl[i]);
        }

        box.onChange = [this]
        {
            if (updating) return;
            int i = box.getSelectedId() - 1;
            if (i >= 0 && i < proc.getLibrary().size()) proc.loadSound (proc.getLibrary().getReference (i).file);
        };
        rootSlider.onValueChange = [this] { if (! updating) proc.setCurrentRoot ((int) rootSlider.getValue()); };
        delBtn.onClick = [this] { proc.deleteCurrent(); };
        folderBtn.onClick = [this] { proc.getLibraryDir().revealToUser(); };
        loadBtn.onClick = [this]
        {
            chooser = std::make_unique<FileChooser> (T8 ("mp3を選択"), File(), proc.getWildcard());
            Component::SafePointer<Mp3SamplerEditor> safe (this);
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems,
                                  [safe] (const FileChooser& fc)
                                  {
                                      if (safe == nullptr) return;
                                      for (auto& f : fc.getResults()) safe->proc.importFile (f);
                                  });
        };

        proc.addChangeListener (this);
        refresh();
        setSize (520, 360);
    }
    ~Mp3SamplerEditor() override { proc.removeChangeListener (this); }

    void changeListenerCallback (ChangeBroadcaster*) override { refresh(); }

    void refresh()
    {
        const ScopedValueSetter<bool> svs (updating, true);
        box.clear (dontSendNotification);
        auto& lib = proc.getLibrary();
        int sel = 0;
        for (int i = 0; i < lib.size(); ++i)
        {
            box.addItem (lib.getReference (i).file, i + 1);
            if (lib.getReference (i).file == proc.getCurrentFile()) sel = i + 1;
        }
        box.setSelectedId (sel, dontSendNotification);
        rootSlider.setValue (proc.getCurrentRoot(), dontSendNotification);
        status.setText (lib.isEmpty() ? T8 ("mp3をここにドロップ、または「読み込む」を押してください")
                                      : T8 ("保存済み: ") + String (lib.size()) + T8 (" 個（次回以降も選べます）"), dontSendNotification);
        rootSlider.setEnabled (! lib.isEmpty());
        delBtn.setEnabled (! lib.isEmpty());
    }

    bool isInterestedInFileDrag (const StringArray& files) override
    {
        for (auto& f : files) if (proc.isAudioFile (File (f))) return true;
        return false;
    }
    void fileDragEnter (const StringArray&, int, int) override { dragging = true; repaint(); }
    void fileDragExit (const StringArray&) override { dragging = false; repaint(); }
    void filesDropped (const StringArray& files, int, int) override
    {
        dragging = false; repaint();
        for (auto& f : files) proc.importFile (File (f));
    }

    void paint (Graphics& g) override
    {
        g.fillAll (Colour (0xff202225));
        g.setColour (dragging ? Colour (0xff6b9bff) : Colour (0xff4a4d52));
        g.drawRoundedRectangle (dropArea.toFloat(), 8.0f, dragging ? 3.0f : 1.5f);
        g.setColour (Colours::grey);
        g.setFont (14.0f);
        g.drawText (T8 ("ここにmp3をドロップして追加"), dropArea, Justification::centred);
    }

    void resized() override
    {
        auto a = getLocalBounds().reduced (12);
        auto top = a.removeFromTop (28);
        folderBtn.setBounds (top.removeFromRight (90)); top.removeFromRight (6);
        delBtn.setBounds (top.removeFromRight (56));    top.removeFromRight (6);
        loadBtn.setBounds (top.removeFromRight (130));  top.removeFromRight (6);
        box.setBounds (top);
        a.removeFromTop (8);
        auto r = a.removeFromTop (28);
        rootLabel.setBounds (r.removeFromLeft (110));
        rootSlider.setBounds (r.removeFromLeft (200));
        a.removeFromTop (8);
        dropArea = a.removeFromTop (60);
        a.removeFromTop (8);
        status.setBounds (a.removeFromTop (22));
        a.removeFromTop (6);
        for (int i = 0; i < 3; ++i)
        {
            auto row = a.removeFromTop (26);
            lb[i].setBounds (row.removeFromLeft (70));
            sl[i].setBounds (row);
        }
        a.removeFromTop (8);
        keyboard.setBounds (a);
    }

private:
    Mp3SamplerProcessor& proc;
    ComboBox box;
    TextButton loadBtn, delBtn, folderBtn;
    Slider rootSlider, sl[3];
    Label rootLabel, status, lb[3];
    std::unique_ptr<SA> att[3];
    MidiKeyboardComponent keyboard;
    std::unique_ptr<FileChooser> chooser;
    Rectangle<int> dropArea;
    bool dragging = false, updating = false;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Mp3SamplerEditor)
};

AudioProcessorEditor* Mp3SamplerProcessor::createEditor() { return new Mp3SamplerEditor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Mp3SamplerProcessor(); }
