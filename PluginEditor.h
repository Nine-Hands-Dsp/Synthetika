#pragma once
#include "PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include "Layout.h"
#include "NineHandsMenu.h"
#include "NineHandsWindow.h"
#include "NHKnob.h"

//==============================================================================
// Tambour de selection (intervalles) : cylindre vertical centre sur l'ecran qui l'ouvre, molette puis clic,
// Entree / Echap ; fond presque opaque qui masque tout ce qui est dessous, halo de la couleur, aide en dessous.
//==============================================================================
class DrumSelector : public juce::Component
{
public:
    DrumSelector (juce::StringArray items, int current, juce::Rectangle<float> anchor, juce::Colour accent, juce::Typeface::Ptr face,
                  std::function<void (int)> onChoose);
    void paint (juce::Graphics&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    std::function<void()> onClose;
    float unit = 1.0f;                 // pixels par unite du plugin
private:
    void choose();
    juce::StringArray items; int sel; float scroll; juce::Rectangle<float> anchor; juce::Colour accent; juce::Typeface::Ptr face;
    std::function<void (int)> onChoose;
    float dragY0 = 0, scroll0 = 0; bool dragged = false;
};

//==============================================================================
// Editeur de pas de l'arpegiateur (motif STEPS) : panneau en surimpression, 16 pas (note de l'accord ou intervalle,
// octave, accent, note / silence / liaison), longueur, mode, gate et swing ; ferme par Echap, la croix ou un clic dehors
//==============================================================================
class ArpStepEditor : public juce::Component
{
public:
    ArpStepEditor (SynthetikaProcessor& p, juce::Typeface::Ptr bold, juce::Typeface::Ptr med);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    std::function<void()> onClose;
    float unit = 1.0f;
    int drawnPlay = -2;
    static juce::Rectangle<float> panel() { return { 140.0f, 205.0f, 895.0f, 440.0f }; }
    static juce::Rectangle<float> stepRow() { return { 140.0f, 318.0f, 895.0f, 24.0f }; }
private:
    enum Zone { zNone, zClose, zModeChord, zModeIv, zLenDn, zLenUp, zGate, zSwing, zValue, zOct, zAcc, zKind, zOutside };
    struct Hit { Zone z = zNone; int step = -1; };
    Hit hitAt (juce::Point<float> u) const;
    juce::Rectangle<float> col (int k, float y, float h) const;
    synthetika::pad::ArpStep step (int k) const { return synthetika::pad::ArpStep::unpack (proc.arpSteps[k].load()); }
    void setStep (int k, const synthetika::pad::ArpStep& s) { proc.setArpStep (k, s.pack()); repaint(); }
    void changeValue (int k, int d);
    void setParam (const char* id, float plain);
    void dragSlider (Zone z, float ux);
    SynthetikaProcessor& proc;
    juce::Typeface::Ptr bold, med;
    Hit drag; float dragY0 = 0.0f; int dragAcc = 0;
};

//==============================================================================
class SynthetikaEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SynthetikaEditor (SynthetikaProcessor&);
    ~SynthetikaEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;
    void visibilityChanged() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static constexpr float baseW = layout::frameW, baseH = layout::frameH;
    static constexpr int defaultH = 495, maxH = 1114;    // format double : 60 % = 495 (taille minimale), 100 % = 743, jusqu'a 150 %     // format double : hauteur de Ring Think = taille par defaut « 100 % », jusqu'a 200 %
    static constexpr int numSizes = 3;          // 60 % (defaut) / 75 % / 100 %, comme les autres pedales doubles
    static int sizeHeight (int idx);
    void setScaledHeight (int h);
    void forceRenderScale (float sc) { forcedScale = sc; rebuildCaches (sc); }

private:
    enum HitKind { hNone, hPresetPrev, hPresetName, hPresetNext, hSave, hDelete, hEngine, hMode, hPrePost, hOn, hIntArrow, hIntDisp, hFs, hHandle, hOctOn, hRingTrack, hPadSw, hBloom };
    struct Hit { HitKind kind = hNone; int a = -1, b = 0; };
    Hit hitAt (juce::Point<float> u) const;
    int learnIndexForHit (const Hit&) const;
    int moduleAtSlot (int slot) const;                 // slot 3-5 -> module 3 (ring), 4 (crush), 5 (verb)
    int slotOfModule (int m) const;
    float columnDx (int m) const;                      // decalage horizontal d'une colonne deplacee (ordre + glisser)
    void layoutKnobs();

    void timerCallback() override;
    void useSoftwareRenderer();
    void askRepaint (juce::Rectangle<int> r);
    void askRepaintUnits (juce::Rectangle<float> r) { askRepaint (scaled (r)); }
    void rebuildCaches (float scale = 0.0f);
    float physicalScale() const;
    juce::Rectangle<int> scaled (juce::Rectangle<float> r) const;
    float unitScale() const { return (float) getHeight() / baseH; }

    void buildPrint();
    juce::Path textPath (const juce::String& s, float em, int font, float track, int anchor, float sy = 1.0f, bool ink = false, float rot = 0.0f) const;
    void drawPrint (juce::Graphics&, int mod, float dx);
    void drawModuleControls (juce::Graphics&, int m, float dx);
    void drawPresetBar (juce::Graphics&);
    void drawFootswitch (juce::Graphics&);

    void showContextMenu (int learnIdx);
public:
    juce::PopupMenu buildContextMenu (int learnIdx = -1);   // menu clic droit (aussi pour l'outil de controle des menus)
private:
    void showPresetMenu();
    void stepPreset (int delta);
    void say (const juce::String&);                        // message bref a la place du nom du preset
    juce::String buildPresetLine() const;
    void openDrum (int which);
    void toggleParam (const char* id);
    void setChoice (const char* id, int idx);
    void stepChoice (const char* id, int delta);
    juce::String dispText (int d) const;
    juce::String statusText (const juce::String& id) const;
    void showStatus (const juce::String& id);

    SynthetikaProcessor& proc;
    NineHandsMenu::MenuLnf menuLnf;
    NineHandsWindow::HostLock hostLock;    // fenetre du DAW : jamais sous 60 %, jamais au-dela de 150 %
    NineHandsWindow::SizeKeeper sizeKeeper;
    NineHandsPresets::Menus userPresets { proc.presets, *this, [this] (const juce::String& s) { say (s); } };
    juce::Typeface::Ptr boldFace, medFace;
    juce::Image background, bgScaled, columns[3], columnsScaled[3];
    juce::Image keyEngUp[6], keyEngDn[6], keyModeUp, keyModeDn, swOnOff, swOnOn, swPPOff, swPPOn, fsRefl;
    std::unique_ptr<juce::Drawable> logo;

    struct PrintItem { juce::Path path; juce::Colour col; int mod; };
    std::vector<PrintItem> print;
    struct FrameItem { juce::Rectangle<float> r; float rad, w; juce::Colour col; bool hasGap; juce::Rectangle<float> gap; };
    std::vector<FrameItem> frames;
    juce::Path engLabel[6], modeLabel[4], onLabel;
    struct EmblemBar { juce::Path path; juce::Colour col; };
    std::vector<EmblemBar> emblem;          // arc-en-ciel : allume quand la pedale est active, eteint en bypass
    juce::Rectangle<float> emblemArea;
    void drawEmblem (juce::Graphics&);

    std::vector<std::unique_ptr<nh::Knob>> knobs;
    std::vector<int> knobModule;                       // colonne qui porte le potard (-1 = fixe)
    std::vector<juce::String> knobParam;

    bool sizeReady = false;
    int cacheW = 0, cacheH = 0, resizeSettle = 0;
    float cacheScale = 0.0f, forcedScale = 0.0f;
    void* lastPeer = nullptr;
    double lastPaintMs = 0, repaintAskedMs = 0, lastScaleCheckMs = 0, lastRendererCheckMs = 0;

    // etat affiche
    float lastVals[64] {};
    int lastPresetCounter = -1;
    juce::String presetLine, statusLine, drawnStatusLine;
    double statusUntil = 0;
    float statusAlpha = 0, drawnStatus = -1;
    float ledIn = 0, ledOut = 0, fsLevel = 0, drawnLedIn = -1, drawnLedOut = -1, drawnFs = -1, ledGate = 0, drawnLedGate = -1;
    double clipUntil = 0;
    int hoverPreset = 0, glowPercent = 100;
    Hit pressedHit;
    // glisser une colonne (Ring Mod, Bitcrush, Gated Reverb)
    int dragModule = -1; float dragStartX = 0, dragOffset = 0;
    std::unique_ptr<DrumSelector> drum;
    std::unique_ptr<ArpStepEditor> arpEd;
public:
    void openArpEditor();
private:
    juce::String learnLine; double learnUntil = 0;
    int lastMidi = 0, midiFlash = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SynthetikaEditor)
};
