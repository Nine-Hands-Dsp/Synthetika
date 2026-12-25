#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include "SynthDSP.h"
#include "NineHandsPresets.h"
#include "NineHandsSize.h"

//==============================================================================
// SYNTHETIKA (NINE HANDS | DSP) - synthe guitare.
// Voir README.md et SynthDSP.h.
//==============================================================================

struct SynthPreset
{
    const char* name;
    // input, mix, output (dB, %, dB) ; synthe
    float input, mix, output;
    bool synthOn; float synthMix; int engine, int1, int2;      // int2 : -99 = coupe
    bool distOn; float distGain; int distMode, distPos;         // distPos : 0 pre, 1 post, 2 les deux
    bool modOn; float modDepth, modMix;
    bool ringOn; float ringFreq, ringMix;
    bool crushOn; float crush, bits;
    bool verbOn; float verbTime, verbMix;
    int order;
    bool octOn = false; float oct2 = 0.0f, oct1 = 70.0f, octUp = 0.0f;   // octaver : niveaux -2 / -1 / +1 (%)
    bool ringTrack = false;                                              // Ring Mod : porteuse = note jouee x rapport
    float swell = 0.0f;                                                  // SWELL (%)
    bool arpOn = false; int arpPattern = 0, arpRate = 4, arpOct = 1, arpTempo = 0;   // arpTempo 0 = tempo du projet
    bool verbBloom = false;                                              // reverb BLOOM (ambiance 1 a 20 s)
    float arpGate = 55.0f, arpSwing = 0.0f; int arpLength = 8; bool arpStepInterval = false;
    const char* arpSeq = nullptr;
    int droneMode = 0;
    int droneTime = 2;                                                   // TEXTURE : 2, 5, 10, 20, 30, 60 s                                                   // DRONE : 0 TEXTURE (bourdon vivant), 1 NOTE (note tenue)                                        // pas du motif STEPS (texte, nullptr = motif par defaut)
};

class SynthetikaProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    SynthetikaProcessor();
    ~SynthetikaProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Synthetika"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 1.2; }

    // ---------------- presets ----------------
    static int getNumFactoryPresets();
    static const SynthPreset& getFactoryPreset (int i);
    int getNumPrograms() override { return getNumFactoryPresets(); }
    int getCurrentProgram() override { return juce::jmax (0, currentPreset.load()); }
    void setCurrentProgram (int i) override;
    const juce::String getProgramName (int i) override { return getFactoryPreset (i).name; }
    void changeProgramName (int, const juce::String&) override {}

    void applyFactoryPreset (int i);
    static bool isPresetParam (const juce::String& id);          // reglage enregistre dans les presets (ni footswitch, ni jeu au pied)
    void markModified() { currentPreset = NineHandsPresets::editedIndex; }       // son nom reste affiche, suivi de « * »
    std::atomic<int> currentPreset { 0 };                        // 0.. usine, puis userIndex / editedIndex de NineHandsPresets.h
    std::atomic<int> presetCounter { 0 };                        // +1 a chaque preset charge
    void writePreset (juce::XmlElement&) const;        // presets du dossier choisi (NineHandsPresets.h)
    void readPreset (const juce::XmlElement&);
    NineHandsPresets::Library presets { JucePlugin_Name, [this] (juce::XmlElement& x) { writePreset (x); }, [this] (const juce::XmlElement& x) { readPreset (x); },
                                        [this] { currentPreset = NineHandsPresets::userIndex; ++presetCounter; }, [] (NineHandsPresets::Library& l) { importOldPresets (l); } };
    static void importOldPresets (NineHandsPresets::Library&);   // presets d'avant : dossier « User Presets » et emplacements User 1-9

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void setParamValue (const juce::String& id, float plain);
    float plain (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    // ---------------- MIDI Learn : toutes les commandes de la facade ----------------
    enum LearnType { learnContinuous, learnToggle, learnSelector, learnFootswitch };
    struct LearnDef { const char* id; const char* name; int type; };
    static constexpr int numLearn = 47;
    static const LearnDef& learnDef (int i);
    static int learnIndexOf (const juce::String& id);
    std::atomic<int> ccMap[numLearn];
    std::atomic<int> learnTarget { -1 }, lastLearned { -1 };
    void resetMidiMap() { for (auto& c : ccMap) c.store (-1); }
    std::atomic<int> midiCounter { 0 };

    // ---------------- affichage ----------------
    std::atomic<float> inLevel { 0.0f }, outLevel { 0.0f }, trackedHz { 0.0f }, gateLevel { 0.0f };
    NineHandsSize::OwnSize ownSize;          // taille choisie pour cette fenêtre, enregistrée avec le projet
    // motif STEPS de l'arpegiateur : 16 pas (pad::ArpStep::pack), lus sans verrou par le thread audio
    std::atomic<std::uint32_t> arpSteps[16];
    juce::String arpSeqText() const;
    void setArpSeqText (const juce::String& s);
    static juce::String defaultArpSeq();
    void setArpStep (int i, std::uint32_t v) { arpSteps[juce::jlimit (0, 15, i)].store (v); markModified(); }
    int arpPlayingStep() const { return engine.arpPlayStep.load (std::memory_order_relaxed); }   // taille choisie au menu pour ce projet (0..2), -1 = taille par defaut choisie

private:
    void timerCallback() override;                 // anti-gel : vide la file des valeurs demandees par le MIDI
    void handleMidi (juce::MidiBuffer&);
    void queueParam (int learnIdx, float norm01);
    void applyPreset (const SynthPreset& p);
    void readParams (synthetika::Params& p);

    synthetika::Engine engine;
    double sr = 48000.0;
    juce::RangedAudioParameter* learnParam[numLearn] {};
    std::atomic<float> pendingValue[numLearn];
    std::atomic<bool>  pendingSet[numLearn];
    int prevCC[numLearn] {};

    // pedale d'expression : rampe lineaire sur l'intervalle mesure entre deux CC, course apprise, zones mortes
    struct Ramp { bool active = false; float value = 0, target = 0, step = 0; int left = 0; juce::int64 lastTime = 0; int msb = -1; float lo = 1, hi = 0; };
    Ramp ramps[numLearn];
    juce::int64 sampleClock = 0;
    std::atomic<int> pendingProgram { -1 };


    std::atomic<float>* raw[64] {};   // >= nombre d identifiants de rawIds (42 en 1.9.0, verifie par static_assert)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SynthetikaProcessor)
};
