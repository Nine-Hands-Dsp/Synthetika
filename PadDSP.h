#pragma once
// SYNTHETIKA (NINE HANDS | DSP) - nappes, drones, pads et arpegiateur (1.9.0)
//
// Principes retenus apres recherche (Boss SY-1 / SY-1000 HOLD et pads a attaque lente, EHX Superego / Freeze,
// Meris Enzo (sustain sans fin, mode arpege), Boss SG-1 Slow Gear et EHX Attack Decay (montee de volume par note),
// supersaw du Roland JP-8000 analysee par Adam Szabo, reverbs a reseau de retards (FDN) facon Valhalla / Eventide) :
//  - une note TENUE n'est pas un echantillon de guitare mis en boucle (grain, clics de boucle, battements figes) :
//    on capture la HAUTEUR de chaque note de l'accord (moyenne sur ~50 ms dans le banc de filtres polyphonique)
//    puis on la rejoue avec de vrais oscillateurs, sans fin, sans le moindre artefact ;
//  - oscillateurs a tables d'onde limitees en bande (une table par octave, interpolation d'Hermite) : aucun
//    repliement, meme sur les notes aigues ;
//  - epaisseur facon supersaw : oscillateurs desaccordes selon la courbe mesuree par Szabo, phases libres (jamais
//    deux attaques identiques), equilibre centre / cotes de Szabo, passe-haut a la fondamentale sur les nappes STRINGS ;
//  - vie de la nappe : derive lente de chaque voix (+/-2 cents), filtre qui respire (LFO tres lent, propre a chaque
//    note), panoramique des oscillateurs : nappe stereo large qui ne bat jamais de facon reguliere ;
//  - filtre passe-bas 4 poles (deux SVF TPT en cascade, Butterworth) suivi de la note, comme un synthe a clavier.
#include <cmath>
#include <array>
#include <vector>
#include <algorithm>
#include <cstdint>

namespace synthetika
{
namespace pad
{
constexpr float kPi = 3.14159265358979f, kTwoPi = 6.28318530717959f;

// ------------------------------------------------------------------ tables d'onde limitees en bande
// 11 niveaux : 1024, 512, ... 1 harmonique(s) ; 4096 points + 3 points de garde (interpolation d'Hermite)
struct WaveTables
{
    static constexpr int N = 4096, Levels = 11;
    std::vector<float> saw, sq;                       // Levels x (N + 3)
    static const WaveTables& get() { static const WaveTables w; return w; }
    const float* sawL (int l) const { return saw.data() + (size_t) l * (N + 3); }
    const float* sqL  (int l) const { return sq.data()  + (size_t) l * (N + 3); }
    // niveau a utiliser pour une frequence (le plus riche sans depasser ~0,45 fs)
    static int levelFor (float f, float sr)
    {
        const float hmax = 0.45f * sr / std::max (1.0f, f * 1.03f);
        int l = 0;
        while (l < Levels - 1 && (float) (1024 >> l) > hmax) ++l;
        return l;
    }
    static float read (const float* t, float ph)        // ph dans [0, 1)
    {
        const float x = ph * (float) N;
        const int i = (int) x;
        const float fr = x - (float) i;
        const float* p = t + i;                          // p[0] = t[i - 1] (decalage de garde), p[1] = t[i]
        const float c1 = 0.5f * (p[2] - p[0]);
        const float c2 = p[0] - 2.5f * p[1] + 2.0f * p[2] - 0.5f * p[3];
        const float c3 = 0.5f * (p[3] - p[0]) + 1.5f * (p[1] - p[2]);
        return ((c3 * fr + c2) * fr + c1) * fr + p[1];
    }
private:
    WaveTables()
    {
        saw.assign ((size_t) Levels * (N + 3), 0.0f); sq.assign ((size_t) Levels * (N + 3), 0.0f);
        std::vector<double> sn ((size_t) N);
        for (int n = 0; n < N; ++n) sn[(size_t) n] = std::sin (2.0 * 3.14159265358979323846 * n / N);
        std::vector<double> a ((size_t) N), b ((size_t) N);
        for (int l = 0; l < Levels; ++l)
        {
            const int nh = 1024 >> l;
            std::fill (a.begin(), a.end(), 0.0); std::fill (b.begin(), b.end(), 0.0);
            for (int h = 1; h <= nh; ++h)
            {
                // fenetre de Lanczos legere sur les derniers harmoniques : pas d'ondulation de Gibbs audible
                const double x = 3.14159265358979323846 * h / (nh + 1);
                const double lz = nh > 4 ? std::sin (x) / x : 1.0;
                const double gs = lz / h, gq = (h & 1) ? lz / h : 0.0;
                for (int n = 0; n < N; ++n)
                {
                    const double s = sn[(size_t) (((long long) h * n) % N)];
                    a[(size_t) n] += gs * s;
                    if (gq != 0.0) b[(size_t) n] += gq * s;
                }
            }
            float* ts = saw.data() + (size_t) l * (N + 3);
            float* tq = sq.data() + (size_t) l * (N + 3);
            for (int n = 0; n < N; ++n) { ts[n + 1] = (float) (a[(size_t) n] * 2.0 / 3.14159265358979323846 * 0.92); tq[n + 1] = (float) (b[(size_t) n] * 4.0 / 3.14159265358979323846 * 0.80); }
            ts[0] = ts[N]; ts[N + 1] = ts[1]; ts[N + 2] = ts[2];
            tq[0] = tq[N]; tq[N + 1] = tq[1]; tq[N + 2] = tq[2];
        }
    }
};

struct Svf
{
    float g = 0.1f, k = 1.4f, ic1 = 0, ic2 = 0;
    void set (float hz, float q, float sr) { g = std::tan (kPi * std::clamp (hz, 10.0f, 0.46f * sr) / sr); k = 1.0f / std::max (0.3f, q); }
    float lp (float v0) { const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2; const float v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3; ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; return v2; }
    float hp (float v0) { const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2; const float v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3; ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; return v0 - k * v1 - v2; }
    void reset() { ic1 = ic2 = 0; }
};

// ------------------------------------------------------------------ timbres (un par moteur)
struct Timbre
{
    int uni;            // oscillateurs a l'unisson (1 a 7)
    float detCents;     // ecart des oscillateurs extremes (cents)
    float sideMix;      // equilibre centre / cotes (Szabo : 0 = centre seul, 1 = cotes forts)
    float sq;           // part de carre (0 = scie)
    float sub;          // sous-octave (carre)
    float cut, cutMax;  // coupure = f x cut, plafonnee
    float q;            // resonance du 2e etage
    bool hp;            // passe-haut a la fondamentale (supersaw)
    float lfoDepth;     // respiration du filtre
    float gain;
};
inline const Timbre& padTimbre (int eng)
{
    static const Timbre t[6] = {
        { 3,  9.0f, 0.45f, 0.35f, 0.55f,  5.0f, 2600.0f, 0.75f, false, 0.14f, 0.56f },   // DEEP : basse chaude, sous-octave
        { 2, 13.0f, 0.55f, 0.00f, 0.35f,  7.0f, 5200.0f, 1.00f, false, 0.18f, 0.72f },   // VINTAGE : deux scies facon Juno
        { 2,  9.0f, 0.50f, 0.60f, 0.00f,  9.0f, 7000.0f, 1.35f, false, 0.12f, 0.66f },   // SOLO : impulsion + scie, chantant
        { 7, 38.0f, 0.72f, 0.00f, 0.00f, 12.0f, 9000.0f, 0.70f, true,  0.20f, 1.05f },   // STRINGS : supersaw, ensemble
        { 3, 15.0f, 0.55f, 0.30f, 0.20f,  8.0f, 6000.0f, 0.90f, false, 0.16f, 0.70f },   // HARMONY
        { 5, 26.0f, 0.62f, 0.00f, 0.10f, 10.0f, 8000.0f, 0.80f, true,  0.18f, 1.00f },   // POLY
    };
    return t[std::clamp (eng, 0, 5)];
}
// drone TEXTURE : couches harmoniques (sous-octave, fondamentale, quinte, octave, douzieme, double octave), chacune
// avec sa respiration lente et son filtre qui derive : un bourdon vivant qui evolue sans cesse, jamais en boucle
struct DroneLayer { float ratio, level, amDepth, amHz, cut, det, sq; int uni; float pan; };
inline const DroneLayer* droneLayers()
{
    static const DroneLayer L[6] = {
        { 0.5f, 0.85f, 0.15f, 0.023f, 2.6f,  4.0f, 0.55f, 2,  0.00f },   // sous-octave : assise stable
        { 1.0f, 1.00f, 0.20f, 0.031f, 4.0f,  7.0f, 0.30f, 3,  0.00f },   // fondamentale
        { 1.5f, 0.55f, 0.70f, 0.047f, 5.0f, 11.0f, 0.00f, 3, -0.45f },   // quinte
        { 2.0f, 0.50f, 0.65f, 0.038f, 5.5f, 13.0f, 0.00f, 3,  0.45f },   // octave
        { 3.0f, 0.30f, 0.80f, 0.061f, 4.0f, 15.0f, 0.40f, 2, -0.65f },   // douzieme
        { 4.0f, 0.22f, 0.85f, 0.083f, 3.0f, 17.0f, 0.00f, 2,  0.65f },   // double octave
    };
    return L;
}

inline const Timbre& droneTimbre()
{
    static const Timbre t { 2, 5.0f, 0.50f, 0.25f, 0.0f, 3.2f, 1400.0f, 0.75f, false, 0.30f, 1.0f };
    return t;
}

// ------------------------------------------------------------------ une voix de nappe
struct PadVoice
{
    float f = 110.0f, sr = 48000.0f;
    int uni = 1;
    float ph[7] {}, inc[7] {}, gL[7] {}, gR[7] {}; bool isSide[7] {};
    const float* tbS[7] {}; const float* tbQ[7] {};
    float sqMix = 0.0f, subPh = 0.0f, subInc = 0.0f, subG = 0.0f; const float* tbSub = nullptr;
    Svf a[2], b[2], h[2], sh[2];
    float cutBase = 1000.0f, cutMax = 8000.0f, q2 = 1.3f, lfoDepth = 0.15f; bool hpOn = false;
    float fenv = 0.0f, fenvMul = 1.0f, fenvAmt = 0.0f;
    float lfoPh = 0.0f, lfoInc = 0.0f, drift = 0.0f, driftV = 0.0f;
    float amDepth = 0.0f, amPh = 0.0f, amInc = 0.0f, am = 1.0f, panL = 1.0f, panR = 1.0f;   // respiration lente (drone TEXTURE)
    std::uint32_t rng = 1u;
    // enveloppe
    int stage = 0;                // 0 eteinte, 1 montee, 2 tenue, 3 extinction
    float env = 0.0f, env0 = 0.0f, level = 0.0f, atkPh = 0.0f, atkInc = 1.0f, relMul = 0.999f;
    long gateLeft = -1;
    int tick = 0;

    float rnd() { rng = rng * 1664525u + 1013904223u; return (float) (rng >> 8) / 16777216.0f; }
    bool active() const { return stage != 0; }

    void start (float freq, const Timbre& t, float lvl, float atkSec, long gateSamples, float relSec, float fAmt, float fTau, float srate, bool keepPhase)
    {
        sr = srate; f = freq; level = lvl;
        const auto& W = WaveTables::get();
        uni = std::clamp (t.uni, 1, 7);
        // ecarts de l'unisson : forme de la courbe du JP-8000 (Szabo), normalisee sur l'oscillateur le plus ecarte
        static const float sz7[7] = { -1.0f, -0.5716f, -0.1774f, 0.0f, 0.1810f, 0.5650f, 0.9766f };
        static const float sz5[5] = { -1.0f, -0.42f, 0.0f, 0.45f, 0.97f };
        static const float sz3[3] = { -1.0f, 0.0f, 0.96f };
        static const float sz2[2] = { 0.0f, 1.0f };
        static const float sz1[1] = { 0.0f };
        const float* off = uni == 7 ? sz7 : uni == 5 ? sz5 : uni == 3 ? sz3 : uni == 2 ? sz2 : sz1;
        if (uni == 4 || uni == 6) { uni = uni == 4 ? 3 : 5; off = uni == 3 ? sz3 : sz5; }
        // gains de Szabo (centre / cotes) puis normalisation de puissance
        // notes graves : unisson plus discret (les battements y deviennent un pompage), comme on double une basse
        const float m = t.sideMix * std::clamp (freq / 220.0f, 0.25f, 1.0f);
        const float gc = -0.55366f * m + 0.99785f, gs = -0.73764f * m * m + 1.2841f * m + 0.044372f;
        float pw = 0.0f;
        for (int k = 0; k < uni; ++k) { const bool centre = std::abs (off[k]) < 1.0e-4f; const float g = uni == 1 ? 1.0f : (centre ? gc : gs); pw += g * g; }
        const float norm = 1.0f / std::sqrt (std::max (1.0e-6f, pw));
        for (int k = 0; k < uni; ++k)
        {
            const bool centre = std::abs (off[k]) < 1.0e-4f;
            isSide[k] = ! centre;
            const float g = (uni == 1 ? 1.0f : (centre ? gc : gs)) * norm;
            const float fk = freq * std::exp2 (off[k] * 0.5f * t.detCents / 1200.0f);
            inc[k] = fk / sr;
            if (! keepPhase || stage == 0) ph[k] = rnd();                   // phases libres : chaque attaque differente
            // panoramique : centre au milieu, cotes alternes gauche / droite
            const float pan = uni == 1 ? 0.0f : (std::abs (off[k]) < 1.0e-4f ? 0.0f : (k % 2 == 0 ? -0.75f : 0.75f) * std::min (1.0f, std::abs (off[k]) + 0.4f));
            gL[k] = g * std::sqrt (0.5f * (1.0f - pan)) * 1.41421f; gR[k] = g * std::sqrt (0.5f * (1.0f + pan)) * 1.41421f;
            const int l = WaveTables::levelFor (fk, sr);
            tbS[k] = W.sawL (l); tbQ[k] = W.sqL (l);
        }
        sqMix = t.sq;
        subG = t.sub; subInc = 0.5f * freq / sr; tbSub = W.sqL (WaveTables::levelFor (0.5f * freq, sr));
        if (! keepPhase || stage == 0) subPh = rnd();
        cutBase = std::max (60.0f, freq * t.cut); cutMax = t.cutMax; q2 = t.q * 1.31f; lfoDepth = t.lfoDepth * std::clamp (freq / 150.0f, 0.4f, 1.0f); hpOn = t.hp;
        if (stage == 0) { lfoPh = rnd(); lfoInc = (0.07f + 0.16f * rnd()) / sr; for (int c = 0; c < 2; ++c) { a[c].reset(); b[c].reset(); h[c].reset(); sh[c].reset(); } }
        fenvAmt = fAmt; fenv = fAmt > 0.0f ? 1.0f : 0.0f; fenvMul = fTau > 0.0f ? std::exp (-1.0f / (fTau * sr)) : 0.0f;
        env0 = stage == 0 ? 0.0f : env;
        atkPh = 0.0f; atkInc = 1.0f / std::max (1.0f, atkSec * sr);
        relMul = std::exp (-6.9f / std::max (1.0f, relSec * sr));            // -60 dB en relSec
        gateLeft = gateSamples; stage = 1; tick = 0;
        rng ^= (std::uint32_t) (freq * 977.0f);
    }
    void release (float relSec) { if (stage != 0) { stage = 3; relMul = std::exp (-6.9f / std::max (1.0f, relSec * sr)); } }
    void retune (float freq)        // la note tenue change legerement (glissement) sans reattaque
    {
        const float r = freq / std::max (1.0f, f); f = freq;
        for (int k = 0; k < uni; ++k) inc[k] *= r;
        subInc *= r; cutBase *= r;
    }

    void render (float& outL, float& outR)
    {
        if (stage == 0) return;
        // enveloppe : montee en cosinus sureleve (douce au depart et a l'arrivee), extinction exponentielle
        if (stage == 1)
        {
            atkPh += atkInc;
            if (atkPh >= 1.0f) { atkPh = 1.0f; stage = 2; }
            env = env0 + (level - env0) * (0.5f - 0.5f * std::cos (kPi * atkPh));
        }
        else if (stage == 2) env = level;
        else { env *= relMul; if (env < 1.0e-5f) { stage = 0; env = 0.0f; return; } }
        if (gateLeft > 0 && --gateLeft == 0 && stage != 3) stage = 3;
        // derive analogique lente (+/-2 cents) et respiration du filtre
        if ((tick & 15) == 0)
        {
            const float nz = (rnd() * 2.0f - 1.0f) * 120.0f;
            driftV += 0.0006f * (nz - driftV); drift += 0.0006f * (driftV * 3.0f - drift);
            lfoPh += 16.0f * lfoInc; if (lfoPh >= 1.0f) lfoPh -= 1.0f;
            const float lfo = std::sin (kTwoPi * lfoPh);
            if (amDepth > 0.0f) { amPh += 16.0f * amInc; if (amPh >= 1.0f) amPh -= 1.0f; am = 1.0f - amDepth * (0.5f + 0.5f * std::sin (kTwoPi * amPh)); }
            if (fenvAmt > 0.0f) fenv *= std::pow (fenvMul, 16.0f);
            const float fc = std::min (cutMax * (1.0f + fenvAmt), cutBase * (1.0f + fenvAmt * fenv)) * (1.0f + lfoDepth * lfo);
            const float fcl = std::clamp (fc, 40.0f, 0.45f * sr);
            for (int c = 0; c < 2; ++c) { a[c].set (fcl, 0.541f, sr); b[c].set (fcl, q2, sr); if (hpOn) h[c].set (f * 0.75f, 0.707f, sr); sh[c].set (f * 1.6f, 0.707f, sr); }
        }
        ++tick;
        const float dm = 1.0f + 0.0023f * drift;
        // les oscillateurs desaccordes ne portent que les harmoniques (passe-haut a 1,6 x f) : la fondamentale vient
        // du seul oscillateur central, le grave reste stable (aucun pompage lent des battements sur une note basse)
        float l = 0.0f, r = 0.0f, sl = 0.0f, sr_ = 0.0f;
        for (int k = 0; k < uni; ++k)
        {
            float& p = ph[k];
            p += inc[k] * dm; if (p >= 1.0f) p -= 1.0f;
            float s = WaveTables::read (tbS[k], p);
            if (sqMix > 0.0f) s += sqMix * (WaveTables::read (tbQ[k], p) - s);
            if (isSide[k]) { sl += s * gL[k]; sr_ += s * gR[k]; } else { l += s * gL[k]; r += s * gR[k]; }
        }
        if (uni > 1) { l += sh[0].hp (sl); r += sh[1].hp (sr_); }
        if (subG > 0.0f)
        {
            subPh += subInc * dm; if (subPh >= 1.0f) subPh -= 1.0f;
            const float s = subG * WaveTables::read (tbSub, subPh);
            l += s; r += s;
        }
        if (hpOn) { l = h[0].hp (l); r = h[1].hp (r); }
        l = b[0].lp (a[0].lp (l)); r = b[1].lp (a[1].lp (r));
        outL += l * env * am * panL; outR += r * env * am * panR;
    }
};

// ------------------------------------------------------------------ un groupe de voix (accord tenu, drone, arpege)
template <int NV>
struct PadGroup
{
    std::array<PadVoice, NV> v;
    float sr = 48000.0f;
    void prepare (float s, std::uint32_t seed) { sr = s; for (int k = 0; k < NV; ++k) { v[(size_t) k] = PadVoice(); v[(size_t) k].rng = seed + 7919u * (std::uint32_t) k; } }
    bool active() const { for (auto& x : v) if (x.active()) return true; return false; }
    void releaseAll (float sec) { for (auto& x : v) x.release (sec); }
    void render (float& l, float& r) { for (auto& x : v) x.render (l, r); }
};

// ------------------------------------------------------------------ BLOOM : reverb d'ambiance (FDN 8 lignes)
// reseau de 8 retards premiers entre eux, matrice de Hadamard (orthogonale : aucune energie creee), retards
// lentement modules (interpolation d'Hermite, LFO propres a chaque ligne : pas de resonance metallique), filtre
// d'absorption de Jot dans la boucle (les aigus s'eteignent ~2 fois plus vite que les mediums), diffusion d'entree
// en 4 passe-tout par canal. TIME regle la duree (1 a 20 s) ; tout en haut : FREEZE, la nappe de reverb tient sans fin.
class Bloom
{
public:
    void prepare (float s)
    {
        sr = s;
        static const float ms[8] = { 37.3f, 43.1f, 51.7f, 59.3f, 67.9f, 77.1f, 89.3f, 101.9f };
        for (int k = 0; k < 8; ++k)
        {
            len[k] = ms[k] * 0.001f * sr;
            buf[k].assign ((size_t) (len[k] + 0.004f * sr) + 8, 0.0f);
            w[k] = 0; lp[k] = 0.0f;
            lfo[k] = 0.13f * (float) k; lfoInc[k] = (0.09f + 0.037f * (float) k) / sr;
        }
        static const float apm[2][4] = { { 4.71f, 3.63f, 12.73f, 9.31f }, { 5.17f, 3.97f, 13.61f, 8.69f } };
        for (int c = 0; c < 2; ++c) for (int i = 0; i < 4; ++i) { ap[c][i].assign ((size_t) (apm[c][i] * 0.001f * sr) + 1, 0.0f); apw[c][i] = 0; }
        inHp[0].set (110.0f, 0.6f, sr); inHp[1].set (110.0f, 0.6f, sr); inLp[0].set (9000.0f, 0.6f, sr); inLp[1].set (9000.0f, 0.6f, sr);
        for (int c = 0; c < 2; ++c) { inHp[c].reset(); inLp[c].reset(); }
        frz = 0.0f; curT = -1.0f;
    }
    void clear()
    {
        for (auto& b : buf) std::fill (b.begin(), b.end(), 0.0f);
        for (auto& c : ap) for (auto& a : c) std::fill (a.begin(), a.end(), 0.0f);
        for (float& x : lp) x = 0.0f;
    }
    // t : 0..1 (potard TIME) ; renvoie la queue stereo
    void run (float inL, float inR, float t, float& oL, float& oR)
    {
        if (std::abs (t - curT) > 1.0e-4f || (tick & 63) == 0) setTime (t);
        ++tick;
        const float fz = t >= 0.985f ? 1.0f : 0.0f;
        frz += 0.0004f * (fz - frz);                                       // entree en gel en douceur (~50 ms)
        const float ing = 1.0f - frz;
        float xl = inLp[0].lp (inHp[0].hp (inL)) * ing, xr = inLp[1].lp (inHp[1].hp (inR)) * ing;
        static const float g[4] = { 0.70f, 0.66f, 0.62f, 0.58f };
        for (int i = 0; i < 4; ++i) { xl = allpass (ap[0][i], apw[0][i], xl, g[i]); xr = allpass (ap[1][i], apw[1][i], xr, g[i]); }
        float y[8];
        for (int k = 0; k < 8; ++k)
        {
            lfo[k] += lfoInc[k]; if (lfo[k] >= 1.0f) lfo[k] -= 1.0f;
            const float d = len[k] + modDepth * std::sin (kTwoPi * lfo[k]);
            y[k] = readFrac (buf[k], w[k], d);
            // absorption de Jot (gain DC = gLo, gain Nyquist = gHi) ; en gel : rien ne s'eteint
            lp[k] = bLp[k] * y[k] + aLp[k] * lp[k];
            y[k] = lp[k]; out[k] = y[k];
        }
        // Hadamard 8 x 8 (normalisee) : trois etages papillon
        for (int s = 1; s < 8; s <<= 1)
            for (int i = 0; i < 8; i += s << 1)
                for (int j = i; j < i + s; ++j) { const float a = y[j], b = y[j + s]; y[j] = a + b; y[j + s] = a - b; }
        const float hn = 0.35355339f;
        for (int k = 0; k < 8; ++k)
        {
            const float in = (k & 1) ? xr : xl;
            auto& b = buf[k];
            b[(size_t) w[k]] = y[k] * hn + in * 0.5f;
            if (++w[k] >= (int) b.size()) w[k] = 0;
        }
        // sorties : combinaisons decorrelees des lignes (stereo large, centre stable)
        oL = 0.42f * (yo (0) - yo (2) + yo (4) - yo (6) + 0.6f * (yo (1) + yo (7)));
        oR = 0.42f * (yo (1) - yo (3) + yo (5) - yo (7) + 0.6f * (yo (0) + yo (6)));
    }
    static float decaySeconds (float t) { return 1.0f * std::pow (20.0f, std::clamp (t, 0.0f, 1.0f)); }
private:
    float yo (int k) const { return out[k]; }
    static float allpass (std::vector<float>& d, int& wp, float x, float g)
    {
        const float v = d[(size_t) wp];
        const float u = x + g * v;
        d[(size_t) wp] = u;
        if (++wp >= (int) d.size()) wp = 0;
        return v - g * u;
    }
    static float readFrac (const std::vector<float>& b, int wp, float d)
    {
        const int n = (int) b.size();
        float pos = (float) wp - d; while (pos < 0.0f) pos += (float) n;
        const int i = (int) pos; const float fr = pos - (float) i;
        const float y0 = b[(size_t) ((i - 1 + n) % n)], y1 = b[(size_t) (i % n)], y2 = b[(size_t) ((i + 1) % n)], y3 = b[(size_t) ((i + 2) % n)];
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * fr + c2) * fr + c1) * fr + y1;
    }
    void setTime (float t)
    {
        curT = t;
        const bool freeze = t >= 0.985f;
        const float rt = decaySeconds (t);
        for (int k = 0; k < 8; ++k)
        {
            if (freeze) { aLp[k] = 0.0f; bLp[k] = 1.0f; continue; }
            const float gLo = std::pow (10.0f, -3.0f * len[k] / (rt * sr));
            const float gHi = std::pow (10.0f, -3.0f * len[k] / (0.42f * rt * sr));
            aLp[k] = (gLo - gHi) / (gLo + gHi); bLp[k] = gLo * (1.0f - aLp[k]);
        }
        modDepth = 0.0006f * sr;                                            // +/-0,6 ms
    }
    float sr = 48000.0f, curT = -1.0f, frz = 0.0f, modDepth = 20.0f;
    unsigned tick = 0;
    std::vector<float> buf[8]; int w[8] {}; float len[8] {}, lp[8] {}, aLp[8] {}, bLp[8] {}, lfo[8] {}, lfoInc[8] {}, out[8] {};
    std::vector<float> ap[2][4]; int apw[2][4] {};
    Svf inHp[2], inLp[2];
};

// ------------------------------------------------------------------ arpegiateur
struct ArpSpec
{
    static float rateBeats (int r)       // 1/4, 1/8., 1/8, 1/8T, 1/16, 1/16T, 1/32
    {
        static const float b[7] = { 1.0f, 0.75f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.125f };
        return b[std::clamp (r, 0, 6)];
    }
    static const char* rateName (int r) { static const char* n[7] = { "1/4", "1/8.", "1/8", "1/8T", "1/16", "1/16T", "1/32" }; return n[std::clamp (r, 0, 6)]; }
    static constexpr int numPatterns = 7;   // 0 UP, 1 DOWN, 2 UP/DN, 3 DN/UP, 4 RAND, 5 CHORD, 6 STEPS
    static const char* patternName (int p) { static const char* n[numPatterns] = { "UP", "DOWN", "UP/DN", "DN/UP", "RAND", "CHORD", "STEPS" }; return n[std::clamp (p, 0, numPatterns - 1)]; }
};

// ------------------------------------------------------------------ pas de l'arpege programmable (motif STEPS)
// chaque pas : NOTE / SILENCE / LIAISON (prolonge la note d'avant), degre de l'accord (1 a 6, 7 = tout l'accord)
// ou intervalle depuis la note la plus grave (-12 a +24 demi-tons), octave (-2 a +2), accent
struct ArpStep
{
    enum Kind { note = 0, rest = 1, tie = 2 };
    int kind = note, deg = 1, semi = 0, oct = 0; bool acc = false;
    std::uint32_t pack() const
    {
        return (std::uint32_t) (kind & 3) | ((std::uint32_t) (std::clamp (deg, 1, 7)) << 2) | ((std::uint32_t) (std::clamp (semi, -12, 24) + 12) << 5)
             | ((std::uint32_t) (std::clamp (oct, -2, 2) + 2) << 11) | ((acc ? 1u : 0u) << 14);
    }
    static ArpStep unpack (std::uint32_t v)
    {
        ArpStep s; s.kind = (int) (v & 3u); if (s.kind > 2) s.kind = 0;
        s.deg = std::clamp ((int) ((v >> 2) & 7u), 1, 7); s.semi = (int) ((v >> 5) & 63u) - 12; s.semi = std::clamp (s.semi, -12, 24);
        s.oct = std::clamp ((int) ((v >> 11) & 7u) - 2, -2, 2); s.acc = ((v >> 14) & 1u) != 0; return s;
    }
};
constexpr int kArpSteps = 16;

// sequence des notes de l'arpege (notes triees du grave a l'aigu, repetees sur 1 a 3 octaves)
inline int arpSequence (int pattern, int nNotes, int octaves, int* seq, int maxLen)
{
    const int total = std::min (maxLen / 2, nNotes * std::clamp (octaves, 1, 3));
    int n = 0;
    switch (pattern)
    {
        default:
        case 0: for (int i = 0; i < total; ++i) seq[n++] = i; break;
        case 1: for (int i = total - 1; i >= 0; --i) seq[n++] = i; break;
        case 2: for (int i = 0; i < total; ++i) seq[n++] = i; for (int i = total - 2; i >= 1; --i) seq[n++] = i; break;
        case 3: for (int i = total - 1; i >= 0; --i) seq[n++] = i; for (int i = 1; i < total - 1; ++i) seq[n++] = i; break;
        case 4: for (int i = 0; i < total; ++i) seq[n++] = i; break;     // tirage au hasard a la lecture
        case 5: seq[n++] = 0; break;                                     // CHORD : tout l'accord a chaque pas
        case 6: seq[n++] = 0; break;                                     // STEPS : pas programmes
    }
    return n;
}
} // namespace pad
} // namespace synthetika
