#pragma once
// SYNTHETIKA (NINE HANDS | DSP) - moteur audio : synthe guitare monophonique dans l'esprit du Soklo GS-5 (Audio Hertz).
//   Entree -> [chemin sec] ------------------------------------------------------------\
//          -> [synthe : suivi de hauteur YIN + 5 moteurs + modulation] -> distorsion PRE  -> MIX global -> OUTPUT
//             -> bitcrush / ring mod / gated reverb (ordre reglable) -> distorsion POST --/
// Mesures faites sur les extraits de Soklo fournis par l'utilisateur (nov. 2026) :
//   Deep  : onde quasi carree (3e harmonique ~ -10 dB, 5e ~ -15, pairs ~ -25), fondamentale forte, pas de sous-octave,
//           attaque ~80 ms, glissements continus qui suivent les slides ;
//   Harmony : quinte + octave (+7 / +12) par defaut ;
//   stereo : voix desaccordees + reverb a porte : correlation G/D qui baisse avec la frequence (0,65 a 150-600 Hz, ~0 au-dessus de 3 kHz).
#include <cmath>
#include <array>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <atomic>
#include "OctaveBank.h"
#include "PadDSP.h"

namespace synthetika
{
constexpr float kDuck = 0.7f;   // nouvelle attaque franche pendant qu'une note sonne : l'ancienne note baisse de 3 dB le temps de l'identification
constexpr float kPi = 3.14159265358979f, kTwoPi = 6.28318530717959f;

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }

// ------------------------------------------------------------------ petits filtres
struct OnePole        // passe-bas 1 pole
{
    float a = 0.0f, z = 0.0f;
    void setHz (float hz, float sr) { a = 1.0f - std::exp (-kTwoPi * std::min (hz, 0.45f * sr) / sr); }
    float lp (float x) { z += a * (x - z); return z; }
    float hp (float x) { return x - lp (x); }
    void reset() { z = 0.0f; }
};

struct DcBlock { float x1 = 0, y1 = 0, r = 0.995f; float run (float x) { const float y = x - x1 + r * y1; x1 = x; y1 = y; return y; } void reset() { x1 = y1 = 0; } };

struct Svf            // filtre a variables d'etat (TPT, Zavalishin) : passe-bas / passe-haut
{
    float g = 0.1f, k = 1.4f, ic1 = 0, ic2 = 0;
    void set (float hz, float q, float sr)
    {
        g = std::tan (kPi * std::clamp (hz, 10.0f, 0.46f * sr) / sr);
        k = 1.0f / std::max (0.3f, q);
    }
    float lp (float v0)
    {
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        return v2;
    }
    float hp (float v0)
    {
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        return v0 - k * v1 - v2;
    }
    void reset() { ic1 = ic2 = 0; }
};

struct Biquad         // filtres RBJ (forme transposee II) : pente, cloche, passe-bas / passe-haut du 2e ordre
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    float run (float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void reset() { z1 = z2 = 0; }
    void norm (float a0, float B0, float B1, float B2, float A1, float A2) { b0 = B0 / a0; b1 = B1 / a0; b2 = B2 / a0; a1 = A1 / a0; a2 = A2 / a0; }
    void lp (float hz, float q, float sr) { const float w = kTwoPi * std::min (hz, 0.45f * sr) / sr, c = std::cos (w), al = std::sin (w) / (2 * q); norm (1 + al, (1 - c) * 0.5f, 1 - c, (1 - c) * 0.5f, -2 * c, 1 - al); }
    void hp (float hz, float q, float sr) { const float w = kTwoPi * std::min (hz, 0.45f * sr) / sr, c = std::cos (w), al = std::sin (w) / (2 * q); norm (1 + al, (1 + c) * 0.5f, -(1 + c), (1 + c) * 0.5f, -2 * c, 1 - al); }
    void peak (float hz, float q, float db, float sr)
    {
        const float A = std::pow (10.0f, db / 40.0f), w = kTwoPi * std::min (hz, 0.45f * sr) / sr, c = std::cos (w), al = std::sin (w) / (2 * q);
        norm (1 + al / A, 1 + al * A, -2 * c, 1 - al * A, -2 * c, 1 - al / A);
    }
};

// chorus stereo facon BBD (Juno / CE-2) : deux lignes de retard modulees en opposition de phase (gauche / droite),
// interpolation d'Hermite, couleur analogique (passe-haut 120 Hz pour garder le grave au centre, passe-bas 8 kHz,
// legere saturation du BBD) ; LFO sinus lent, profondeur 0,4 a 3,6 ms autour de 8 ms
struct Chorus
{
    std::vector<float> buf; int w = 0; float sr = 48000, ph = 0; Biquad hp, lpL, lpR;
    void prepare (float s) { sr = s; buf.assign (4096, 0.0f); w = 0; ph = 0; hp.hp (120.0f, 0.7f, sr); lpL.lp (8000.0f, 0.6f, sr); lpR = lpL; hp.reset(); lpL.reset(); lpR.reset(); }
    float tap (float d) const
    {
        float pos = (float) w - d; while (pos < 0.0f) pos += (float) buf.size();
        const int i1 = (int) pos; const float t = pos - (float) i1; const int N = (int) buf.size();
        const float y0 = buf[(size_t) ((i1 - 1 + N) % N)], y1 = buf[(size_t) (i1 % N)], y2 = buf[(size_t) ((i1 + 1) % N)], y3 = buf[(size_t) ((i1 + 2) % N)];
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }
    void run (float inL, float inR, float depth, float rate, float& wl, float& wr)
    {
        buf[(size_t) w] = hp.run (0.5f * (inL + inR));
        ph += rate / sr; if (ph >= 1.0f) ph -= 1.0f;
        const float m = std::sin (kTwoPi * ph), base = 0.0080f * sr, amp = (0.0004f + 0.0032f * depth) * sr;
        const float dl = base + amp * m, dr = base - amp * m;
        wl = lpL.run (std::tanh (1.1f * tap (dl)) / 1.1f);
        wr = lpR.run (std::tanh (1.1f * tap (dr)) / 1.1f);
        w = (w + 1) % (int) buf.size();
    }
};

struct Ladder         // passe-bas 4 poles facon transistor (moteur VINTAGE), saturation douce dans la boucle
{
    float s[4] {}, g = 0.1f, res = 0.2f;
    void set (float hz, float r, float sr) { g = std::tan (kPi * std::clamp (hz, 20.0f, 0.45f * sr) / sr); g = g / (1 + g); res = r; }
    float run (float x)
    {
        const float fb = res * 4.0f * s[3];
        float u = std::tanh (x - fb);
        for (int i = 0; i < 4; ++i) { const float v = g * (u - s[i]); const float y = v + s[i]; s[i] = y + v; u = y; }
        return u;
    }
    void reset() { for (auto& v : s) v = 0; }
};

// ------------------------------------------------------------------ oscillateurs PolyBLEP (sans repliement audible)
inline float blep (float t, float dt)
{
    if (t < dt)       { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt){ t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

struct Osc
{
    float ph = 0.0f;
    // avance et renvoie scie, carre (rapport cyclique duty) dans s, q
    void tick (float dt, float duty, float& saw, float& sq)
    {
        saw = 2.0f * ph - 1.0f - blep (ph, dt);
        float p2 = ph + 1.0f - duty; if (p2 >= 1.0f) p2 -= 1.0f;
        sq = (ph < duty ? 1.0f : -1.0f) + blep (ph, dt) - blep (p2, dt);
        ph += dt; if (ph >= 1.0f) ph -= 1.0f;
    }
};
// ------------------------------------------------------------------ suivi de hauteur monophonique (v1.2)
// Signal decime vers ~11-12 kHz ; de 28 Hz (basse 5 cordes en Si, guitares 7 et 8 cordes) a 1,6 kHz.
//  - YIN (difference normalisee cumulee), fenetre adaptee a la note en cours, affinage a pleine resolution ;
//  - a chaque attaque, IDENTIFICATION de la nouvelle note : les autres cordes peuvent continuer a sonner (arpege,
//    accord laisse sonner) ; on compare, harmonique par harmonique, l'energie juste apres l'attaque a celle juste
//    avant : seule la note qui vient d'etre jouee voit ses harmoniques monter. Le melange des cordes (dont la
//    periode commune tombe souvent une octave ou une quinte sous les notes) ne peut plus etre pris pour la note ;
//  - ensuite SUIVI GUIDE : on suit le creux de la periode autour de la note identifiee (bends, vibrato, slides,
//    legato jusqu'a 3 demi-tons) sans sauter sur une autre corde qui sonne encore.
class PitchTracker
{
public:
    bool busy() const { return identifying; }                               // attaque en cours d'identification
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate;
        dec = std::max (1, (int) std::lround (sampleRate / 11025.0));
        dsr = sr / (float) dec;
        tauMax = std::min (kTauCap, (int) (dsr / 19.5f));
        aa1.set (dsr * 0.42f, 0.54f, sr); aa2.set (dsr * 0.42f, 1.31f, sr);
        hp.set (12.0f, 0.7f, sr);
        buf.assign (kBuf, 0.0f); w = 0; cnt = 0; hopCnt = 0; written = 0;
        fbuf.assign (kFBuf, 0.0f); fw = 0;
        freq = 0; conf = 0; lastTau = 0; expTau = 0; identifying = false; identified = false;
        d.assign ((size_t) kTauCap + 2, 0.0f);
    }
    bool push (float x)
    {
        const float xh = hp.hp (x);
        fbuf[(size_t) fw] = xh; fw = (fw + 1) & (kFBuf - 1);
        x = aa2.lp (aa1.lp (xh));
        if (++cnt < dec) return false;
        cnt = 0;
        buf[(size_t) w] = x; w = (w + 1) & (kBuf - 1); ++written;
        // pas d'analyse : 16 echantillons decimes (~1,5 ms), plus long dans le grave (~1/6 de periode, 4 ms au plus)
        const int hop = identifying || shortWin || lastTau <= 96 ? kHop : std::min (48, lastTau / 6);
        if (++hopCnt < hop) return false;
        hopCnt = 0;
        analyse();
        return true;
    }
    // nouvelle attaque : fenetre courte et identification de la note qui vient d'etre jouee
    void onset() {
#ifdef SYN_DEBUG
        std::printf ("  ONSET t=%.3f\n", (double) written / dsr);
#endif
        shortWin = true; shortHold = 8; identifying = true; onsetWritten = written; preReady = false; lastChoice = 0; lastCand = 0; curTauAtOnset = expTau; fwOnset = fw; }
    void resetWindow() { onset(); }
    // note suivie par le moteur (0 = aucune) : guide l'analyse en dehors des attaques
    void setExpected (float hz) { expTau = hz > 1.0f ? dsr / hz : 0.0f; }
    float frequency() const { return freq; }
    float confidence() const { return conf; }
    // vrai une fois apres l'identification d'une attaque (la hauteur rendue est celle de la nouvelle note)
    bool takeIdentified() { const bool r = identified; identified = false; return r; }

private:
    static constexpr int kBuf = 2048, kTauCap = 640, kHop = 16, kFBuf = 8192;

    void analyse()
    {
        if (shortHold > 0) --shortHold;
        conf = 0.0f;
        if (identifying) { identify(); return; }
        if (diffMode && (written - diffStart > (long) (0.08f * dsr) || expTau <= 0.0f)) diffMode = false;
        // note tenue : fenetre d'au moins ~15 ms (plusieurs periodes dans l'aigu : justesse stable meme quand la note s'eteint)
        const int win = shortWin ? 96 : (lastTau > 0 ? std::clamp (std::max ((int) ((lastTau > 100 ? 1.1f : 1.4f) * (float) lastTau), (int) (0.015f * dsr)), 96, 400) : 300);
        const int tauMin = std::max (2, (int) (dsr / 1600.0f));
        const int span = win + tauMax;
        const int start = (w - span + kBuf) & (kBuf - 1);
        float frame[400 + kTauCap];
        for (int i = 0; i < span; ++i) frame[i] = buf[(size_t) ((start + i) & (kBuf - 1))];
        // note grave suivie : moyenne glissante (~1/6 de periode) qui ne garde que les premiers harmoniques
        if (! shortWin && ! identifying && lastTau > 100)
        {
            const int M = lastTau / 6;
            float acc = 0.0f, hist[128] {}; int h = 0;
            for (int i = 0; i < span; ++i) { acc += frame[i] - hist[h]; hist[h] = frame[i]; h = (h + 1) % M; frame[i] = acc / (float) M; }
        }
        const float* now = frame + tauMax;
        float energy = 0.0f;
        for (int j = 0; j < win; ++j) energy += now[j] * now[j];
        if (energy < 2.0e-8f * (float) win) return;

        // zone guidee : +/- 3 demi-tons autour de la note suivie
        const bool guided = ! identifying && expTau > 0.0f;
        // +/- 2 demi-tons autour de la note suivie, jamais a plus de 3,2 demi-tons de la note identifiee (pas de derive)
        const float aLo = anchorTau > 0.0f ? anchorTau * 0.832f : 0.0f, aHi = anchorTau > 0.0f ? anchorTau * 1.203f : 1e9f;
        // a chaque analyse (1,5 a 4 ms) la note ne peut bouger que de quelques pour-cent (bend, vibrato)
        const int gLo = guided ? std::max (tauMin, (int) std::max (expTau * 0.965f - 1.0f, aLo)) : 0;
        const int gHi = guided ? std::min (tauMax - 1, (int) std::min (expTau * 1.036f + 1.0f, aHi) + 1) : 0;
        const int stopMin = identifying ? tauMax : (guided ? gHi + 1 : 0);

        // creux evalues a leur minimum interpole (parabole) : une periode qui tombe entre deux echantillons decimes
        // (ex. 146,8 Hz) n'est plus jugee moins nette que l'octave du dessous, d'ou moins d'erreurs d'octave
        float run = 0.0f, best = 2.0f; int bestTau = -1; bool found = false;
        int computed = tauMax;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            const float* past = now - tau;
            float s = 0.0f;
            for (int j = 0; j < win; ++j) { const float e = now[j] - past[j]; s += e * e; }
            run += s;
            const float v = run > 0.0f ? s * (float) tau / run : 1.0f;
            d[(size_t) tau] = v;
            const int t = tau - 1;
            if (t > tauMin && d[(size_t) t] <= d[(size_t) t - 1] && d[(size_t) t] <= v)
            {
                const float pv = pmin (d[(size_t) t - 1], d[(size_t) t], v);
                d[(size_t) t] = pv;
                if (! found)
                {
                    if (pv < 0.13f) { best = pv; bestTau = t; found = true; }   // premier creux net : la periode
                    else if (pv < best) { best = pv; bestTau = t; }
                }
            }
            if (found && tau >= stopMin) { computed = tau; break; }          // le reste n'est utile qu'au guidage / a l'identification
        }
        // sous-harmonique ? on prend la plus petite periode tau/k qui forme elle aussi un creux net
        if (bestTau >= tauMin && best <= 0.40f)
            for (int k = 4; k >= 2; --k)
            {
                const int c0 = (int) std::lround ((float) bestTau / (float) k);
                if (c0 - 2 < tauMin) continue;
                int m = c0; for (int t2 = c0 - 2; t2 <= c0 + 2; ++t2) if (d[(size_t) t2] < d[(size_t) m]) m = t2;
                if (m > c0 - 2 && m < c0 + 2 && d[(size_t) m] < std::min (0.30f, best + 0.18f)) { best = d[(size_t) m]; bestTau = m; break; }
            }

        if (guided)
        {
            int m = -1;
            for (int t2 = std::max (gLo, 2); t2 <= gHi && t2 < computed; ++t2)
                if (d[(size_t) t2] <= d[(size_t) t2 - 1] && d[(size_t) t2] <= d[(size_t) t2 + 1] && (m < 0 || d[(size_t) t2] < d[(size_t) m])) m = t2;
            // creux net seulement : avec d'autres cordes qui sonnent, un creux faible derive ; on garde alors la note
            // d'autres cordes sonnent : le creux de la note est moins profond ; on le suit quand meme, mais seulement tout pres
            // de la note identifiee (+/- 0,6 demi-ton), ce qui garde la justesse sans pouvoir deriver vers une autre corde
            // nouvelle note plus aiguee sans attaque detectee, dont la periode divise celle de la note suivie (ex. Do3 apres
            // Sol#1 : 5 periodes = 1) : le creux du guidage existe aussi, mais celui de la vraie note est bien plus net
            if (m > 0)
                for (int k = 6; k >= 3; --k)
                {
                    const int c0 = (int) std::lround ((float) m / (float) k);
                    if (c0 - 2 < tauMin) continue;
                    int q = c0; for (int t2 = c0 - 2; t2 <= c0 + 2; ++t2) if (d[(size_t) t2] < d[(size_t) q]) q = t2;
                    if (q > c0 - 2 && q < c0 + 2 && d[(size_t) q] < 0.08f && d[(size_t) q] < 0.7f * d[(size_t) m])
                    {
                        finish (q, d[(size_t) q]);
#ifdef SYN_DEBUG
                        std::printf ("   sous-periode %.1f d %.2f (guide %.2f)\n", freq, d[(size_t) q], d[(size_t) m]);
#endif
                        return;
                    }
                }
            const bool nearAnchor = m > 0 && anchorTau > 0.0f && std::abs ((float) m / anchorTau - 1.0f) < 0.018f;
            if (m > 0 && (d[(size_t) m] < 0.20f || (mixContext && nearAnchor && d[(size_t) m] < 0.50f)))
            {
                const bool weak = d[(size_t) m] >= 0.20f;
                finish (m, std::min (d[(size_t) m], 0.4f));
                if (weak) freq = smoothMix (freq);                         // creux faible (autres cordes) : mediane des dernieres mesures
#ifdef SYN_DEBUG
                std::printf ("   guide brut %.1f d %.2f\n", freq, d[(size_t) m]);
#endif
                return; }
            if (diffMode) { guidedDiff (gLo, gHi); return; }               // autres cordes encore la : difference avec l'avant-attaque
            // pas de creux pres de la note : seul un changement franc et net (legato plus large) est propose
            // periode commune de cordes qui sonnent ensemble (sous-multiple de la note suivie) : jamais une nouvelle note sans attaque
            bool subOfCur = false;
            for (int k = 2; k <= 8 && bestTau > 0; ++k) if (std::abs ((float) bestTau / (expTau * (float) k) - 1.0f) < 0.03f) subOfCur = true;
            if (! subOfCur && bestTau >= tauMin && best < 0.12f) { finish (bestTau, best); if (best < 0.08f) anchorTau = (float) bestTau;
#ifdef SYN_DEBUG
                std::printf ("   global %.1f d %.2f\n", freq, best);
#endif
            }
            return;
        }
        if (bestTau >= tauMin && best <= 0.40f) { finish (bestTau, best); anchorTau = (float) bestTau; }
    }

    void finish (int tau, float dv)
    {
        float t = (float) tau;
        if (tau > 1 && tau < tauMax)
        {
            const float a = d[(size_t) tau - 1], b = d[(size_t) tau], c = d[(size_t) tau + 1];
            const float den = a - 2 * b + c;
            if (std::abs (den) > 1e-9f) t += std::clamp (0.5f * (a - c) / den, -0.5f, 0.5f);
        }
        if (dv < 0.20f || ! shortWin) { lastTau = tau; if (shortHold == 0) shortWin = false; }
        freq = refine (t * (float) dec);
        conf = 1.0f - dv;
    }

    // ---------------------------------------------------------------- identification de la note jouee
    // YIN differentiel : la difference (x[n] - x[n - tau])^2 apres l'attaque, moins la meme mesure juste avant l'attaque,
    // ne contient plus que la note qui vient d'etre jouee (les cordes qui sonnaient deja s'annulent) ; son premier creux
    // est la periode de la nouvelle note, meme a l'octave ou a la quinte d'une corde qui sonne encore.
    static constexpr int kW = 96;
    void sums (long endIdx, int maxT, float* D, float& E, int W = kW) const
    {
        float x[kW + kTauCap + 2];
        const int n = W + maxT;
        for (int i = 0; i < n; ++i) x[i] = buf[(size_t) ((endIdx - n + i) & (kBuf - 1))];
        const float* now = x + maxT;
        E = 0.0f; for (int j = 0; j < W; ++j) E += now[j] * now[j];
        D[0] = 0.0f;
        for (int tau = 1; tau <= maxT; ++tau)
        {
            const float* past = now - tau; float s = 0.0f;
            for (int j = 0; j < W; ++j) { const float e = now[j] - past[j]; s += e * e; }
            D[tau] = s;
        }
    }
    static void cmnd (const float* D, float* out, int maxT)
    {
        float run = 0.0f; out[0] = 1.0f;
        for (int tau = 1; tau <= maxT; ++tau) { run += D[tau]; out[tau] = run > 1e-20f ? D[tau] * (float) tau / run : 1.0f; }
    }
    // premier creux net deja depasse (< 0.15), sinon plus petit creux si tout l'intervalle est couvert ; -1 = attendre
    int firstDip (const float* dv, int maxT, int tauMin, float thr = 0.15f) const
    {
        int bt = -1; float bv = 2.0f; bool in = false;
        for (int tau = tauMin; tau <= maxT; ++tau)                          // plus profond creux de la premiere zone sous le seuil
        {
            if (dv[tau] < thr) { in = true; if (dv[tau] < bv) { bv = dv[tau]; bt = tau; } }
            else if (in) break;
        }
        if (in && bt > 0 && bt < maxT - 1)
        {
            for (int k = 4; k >= 2; --k)                                       // sous-harmonique ?
            {
                const int c0 = (int) std::lround ((float) bt / (float) k);
                if (c0 - 2 < tauMin) continue;
                int m = c0; for (int t2 = c0 - 2; t2 <= c0 + 2; ++t2) if (dv[t2] < dv[m]) m = t2;
                if (m > c0 - 2 && m < c0 + 2 && dv[m] < std::min (0.30f, bv + 0.18f)) return m;
            }
            return bt;
        }
        if (maxT < tauMax) return -1;
        for (int tau = tauMin; tau < maxT; ++tau) if (dv[tau] < bv) { bv = dv[tau]; bt = tau; }
        return bv < 0.35f ? bt : -1;
    }
    static float pmin (float a, float b, float c)                           // minimum de la parabole passant par 3 points
    {
        const float den = a - 2.0f * b + c;
        if (den <= 1e-9f) return b;
        return std::max (0.0f, b - (a - c) * (a - c) / (8.0f * den));
    }
    static void sharpen (float* dv, int maxT)                                // chaque creux remplace par son minimum interpole
    {
        for (int t = 2; t < maxT; ++t)
            if (dv[t] <= dv[t - 1] && dv[t] <= dv[t + 1]) dv[t] = pmin (dv[t - 1], dv[t], dv[t + 1]);
    }
    static bool isMultiple (int a, int b) { if (b <= 0) return false; const float r = (float) a / (float) b; const int k = (int) std::lround (r); return k >= 2 && std::abs (r - (float) k) < 0.04f * (float) k; }

    // identification en deux temps : d'abord une fenetre courte (4 ms) qui ne rend la note que si elle est sans
    // ambiguite (creux tres net, deux periodes visibles pour ecarter l'octave du dessous), puis la fenetre normale (8 ms)
    static constexpr int kWFast = 48;
    void identify()
    {
        if (identifyW (kWFast, true)) return;
        identifyW (kW, false);
    }
    bool identifyW (int W, bool fast)
    {
        const int tauMin = std::max (2, (int) (dsr / 1600.0f));
        const long post = written - onsetWritten - (long) (0.001f * dsr);
        const int maxT = (int) std::min<long> (tauMax, post - W);
        if (maxT < tauMin + 3) return false;
        if (! preReady)
        {
            const long preEnd = (long) w - (written - onsetWritten) - (long) (0.003f * dsr);
            sums (preEnd, tauMax, Dnew, Enew); sums (preEnd, tauMax, DnewF, EnewF, kWFast); preReady = true;   // references d'avant l'attaque
        }
        const float* Dp = fast ? DnewF : Dnew; const float Ep = fast ? EnewF : Enew;
        float Dn[kTauCap + 2], dA[kTauCap + 2], dB[kTauCap + 2], Dd[kTauCap + 2];
        float En = 0.0f;
        sums ((long) w, maxT, Dn, En, W);
        cmnd (Dn, dA, maxT); sharpen (dA, maxT);
        // pas de nouvelle energie : fausse attaque... sauf si le son brut montre une autre note (meme corde, meme force)
        const bool noNewEnergy = En < 1.2f * Ep && Ep > 1e-9f;
        for (int tau = 0; tau <= maxT; ++tau) Dd[tau] = std::max (0.0f, Dn[tau] - Dp[tau]);
        cmnd (Dd, dB, maxT); sharpen (dB, maxT);
        int tA = firstDip (dA, maxT, tauMin, 0.22f);
        int tB = firstDip (dB, maxT, tauMin);
        // la difference s'annule aussi a 2 ou 3 fois la periode de la nouvelle note ; si elle s'annule deja (en valeur
        // absolue, rapportee a l'energie nouvelle) a la moitie ou au tiers, c'est la note du dessus qui a ete jouee
        if (tB > 0 && En > Ep)
        {
            const float e2 = 2.0f * (En - Ep);
            for (int k = 3; k >= 2; --k)
            {
                const int c0 = (int) std::lround ((float) tB / (float) k);
                if (c0 - 2 < tauMin) continue;
                int m = c0; for (int t2 = c0 - 2; t2 <= c0 + 2; ++t2) if (Dd[t2] < Dd[m]) m = t2;
#ifdef SYN_DEBUG
                std::printf ("   up? k %d c0 %d m %d Dd %.3g e2 %.3g dB %.3f DdtB %.3g\n", k, c0, m, Dd[m], e2, dB[m], Dd[tB]);
#endif
                if (m > c0 - 2 && m < c0 + 2 && Dd[m] < 0.35f * e2 && dB[m] < 0.35f)
                { tB = m; break; }
            }
        }
        if (noNewEnergy)
        {
            if (fast) return false;
            // pas de nouvelle energie (meme corde rejouee, etouffee, frottee) : parmi les creux nets, on prefere une
            // periode liee a la note qui sonnait (meme note, octave, quinte d'octave) au premier creux venu
            if (curTauAtOnset > 0.0f)
            {
                int bestT = -1; float bestS = 9.0f;
                for (int t2 = tauMin + 1; t2 < maxT; ++t2)
                    if (dA[t2] < 0.22f && dA[t2] <= dA[t2 - 1] && dA[t2] <= dA[t2 + 1])
                    {
                        const float r = (float) t2 / curTauAtOnset;
                        bool rel = false;
                        for (float q : { 1.0f, 2.0f, 0.5f, 3.0f, 1.0f / 3.0f }) if (std::abs (r / q - 1.0f) < 0.03f) rel = true;
                        const float sc = dA[t2] - (rel ? 0.08f : 0.0f);
                        if (sc < bestS) { bestS = sc; bestT = t2; }
                    }
                if (bestT > 0) tA = bestT;
            }
            const bool same = tA > 0 && curTauAtOnset > 0.0f && std::abs ((float) tA / curTauAtOnset - 1.0f) <= 0.03f;
            const bool other = tA > 0 && ! same && dA[tA] < 0.22f && ! (curTauAtOnset > 0.0f && std::lround ((float) tA / curTauAtOnset) >= 3 && isMultiple (tA, (int) std::lround (curTauAtOnset)));   // pas la periode commune avec la note d'avant
            if (! other) { if (same || post > (long) (0.06f * dsr)) identifying = false; return false; }
            if (! (lastChoice == 1 && lastCand > 0 && std::abs ((float) tA / (float) lastCand - 1.0f) < 0.03f)) { lastChoice = 1; lastCand = tA; return false; }
#ifdef SYN_DEBUG
            std::printf ("  IDENT-SANS-ENERGIE t=%.3f -> %.1f Hz (A d %.2f, cur %.1f)\n", (double) written / dsr, dsr / tA, dA[tA], curTauAtOnset > 0 ? dsr / curTauAtOnset : 0.f);
#endif
            identifying = false; identified = true; diffMode = false; mixContext = false; anchorTau = (float) tA;
            for (int tau = 0; tau <= maxT; ++tau) d[(size_t) tau] = dA[tau];
            finish (tA, dA[tA]);
            return true;
        }
        const bool ringing = Ep > 0.08f * En;
        // la difference doit vraiment s'annuler a la periode trouvee (par rapport a l'energie nouvelle), sinon c'est du bruit
        const float eNew = std::max (1e-12f, En - Ep);
        // beaucoup de differences negatives = l'ancienne note s'est arretee (meme corde) : la difference n'a plus de sens
        // la periode trouvee par la difference doit aussi laisser une trace dans le son brut (sinon : artefact de la
        // difference, typiquement quand la note d'avant s'est arretee sur la meme corde)
        float aAtB = 9.0f;
        if (tB > 0) for (int t2 = std::max (2, (int) (tB * 0.97f)); t2 <= std::min (maxT, (int) (tB * 1.03f) + 1); ++t2) aAtB = std::min (aAtB, dA[t2]);
        const bool oldStopped = false;
        const bool bOk = tB > 0 && Dd[tB] < 0.5f * eNew && aAtB < 0.6f;
        // note en cours rejouee (meme corde, meme note) : la difference s'annule a sa periode
        int tCur = -1;
        if (curTauAtOnset > 0.0f && curTauAtOnset < (float) maxT - 2.0f)
        {
            const int c0 = (int) std::lround (curTauAtOnset); int m = c0;
            for (int t2 = std::max (2, (int) (curTauAtOnset * 0.97f)); t2 <= std::min (maxT - 1, (int) (curTauAtOnset * 1.03f) + 1); ++t2) if (dB[t2] < dB[m]) m = t2;
            if (dB[m] < 0.10f && Dd[m] < 0.3f * eNew) tCur = m;
        }
        int choice = 0, tBuse = tB;                                          // 1 = melange brut, 2 = differentiel
        if (! ringing || oldStopped) choice = tA > 0 ? 1 : 0;
        else if (bOk && (tA < 0 || isMultiple (tA, tB) || dB[tB] < dA[tA] - 0.05f)) choice = 2;
        else if (tA > 0 && ! (bOk && isMultiple (tA, tB))) choice = 1;
        else if (tCur > 0) { choice = 2; tBuse = tCur; }
        // melange brut dont la periode est un multiple de la note qui sonnait (periode commune de deux cordes, ex.
        // 222 et 186 Hz -> 37 Hz) : ce n'est pas la note jouee
        // (peu d'energie nouvelle et la difference ne retrouve pas cette periode ; une vraie note grave jouee sous un
        // accord, elle, apporte beaucoup d'energie et la difference la confirme)
        const bool bAgrees = tB > 0 && std::abs ((float) tB / (float) std::max (1, tA) - 1.0f) < 0.03f;
        if (choice == 1 && ringing && Ep > 0.5f * En && ! bAgrees && curTauAtOnset > 0.0f && std::lround ((float) tA / curTauAtOnset) >= 3 && isMultiple (tA, (int) std::lround (curTauAtOnset)))
        {
#ifdef SYN_DEBUG
            std::printf ("   REGLE mult : A %.1f d %.3f  B %.1f d %.3f Dd %.3g eNew %.3g Ep/En %.2f\n", dsr / tA, dA[tA], tB > 0 ? dsr / tB : 0.f, tB > 0 ? dB[tB] : 9.f, tB > 0 ? Dd[tB] : 0.f, eNew, Ep / En);
#endif
            choice = tCur > 0 ? 2 : 0, tBuse = tCur;
        }
        const bool late = ! fast && post > (long) (0.100f * dsr);
        if (choice == 0) { if (late) identifying = false; return false; }
        const int tc = choice == 1 ? tA : tBuse;
        // deux analyses concordantes (ou attente trop longue) avant de rendre la note
        // creux tres net et deux periodes entieres deja visibles (l'octave du dessous a pu etre ecartee) : une seule analyse
        const float dTc = choice == 1 ? dA[tc] : dB[tc];
        // fenetre courte : seulement une note sans ambiguite (creux tres net, deux periodes visibles, l'autre lecture d'accord)
        const bool sure = fast && ! ringing && choice == 1 && (float) maxT >= 1.3f * (float) tc + 3.0f && dTc < 0.03f;
        if (fast && ! sure) return false;
        if (! late && ! sure && ! (lastChoice == choice && lastCand > 0 && std::abs ((float) tc / (float) lastCand - 1.0f) < 0.03f))
        { lastChoice = choice; lastCand = tc; return false; }

#ifdef SYN_DEBUG
        std::printf ("  IDENT t=%.3f post=%.1fms %s -> %.1f Hz (A %.1f d %.2f, B %.1f d %.2f) Epre/En %.2f\n", (double) written / dsr, 1000.0 * post / dsr,
                     choice == 1 ? "brut" : "diff", dsr / tc, tA > 0 ? dsr / tA : 0.0f, tA > 0 ? dA[tA] : 9.0f, tB > 0 ? dsr / tB : 0.0f, tB > 0 ? dB[tB] : 9.0f, Epre / std::max (1e-12f, En));
#endif
        identifying = false; identified = true; diffMode = choice == 2; diffStart = written; mixContext = choice == 2;
        for (int tau = 0; tau <= tauMax; ++tau) Dpre[tau] = Dnew[tau];
        Epre = Enew; anchorTau = (float) tc;
        const float* dv = choice == 1 ? dA : dB;
        for (int tau = 0; tau <= maxT; ++tau) d[(size_t) tau] = dv[tau];
        mixHist.fill (0.0f); mixN = 0;
        if (choice == 1) finish (tc, std::min (dv[tc], 0.3f));
        else { float t = (float) tc;
               if (tc > 1 && tc < maxT) { const float a = dv[tc - 1], b = dv[tc], c = dv[tc + 1], den = a - 2 * b + c; if (std::abs (den) > 1e-9f) t += std::clamp (0.5f * (a - c) / den, -0.5f, 0.5f); }
               freq = refineDiff (t * (float) dec, written - onsetWritten); conf = 1.0f - std::min (dv[tc], 0.3f); lastTau = tc; shortWin = false; }
        if (freq > 1.0f) anchorTau = dsr / freq;                            // ancre a la hauteur affinee (pas a la periode entiere)
        return true;
    }
    // suivi guide pendant que les autres cordes sonnent encore (note identifiee par la difference)
    bool guidedDiff (int gLo, int gHi)
    {
        const int maxT = std::min (tauMax, gHi + 1);
        float Dn[kTauCap + 2], dB[kTauCap + 2], Dd[kTauCap + 2]; float En = 0.0f;
        sums ((long) w, maxT, Dn, En);
        for (int tau = 0; tau <= maxT; ++tau) Dd[tau] = std::max (0.0f, Dn[tau] - Dpre[tau]);
        cmnd (Dd, dB, maxT); sharpen (dB, maxT);
        int m = -1;
        for (int t2 = std::max (gLo, 2); t2 < maxT; ++t2)
            if (dB[t2] <= dB[t2 - 1] && dB[t2] <= dB[t2 + 1] && (m < 0 || dB[t2] < dB[m])) m = t2;
        if (m < 0 || dB[m] > 0.06f) return false;
        if (anchorTau > 0.0f && std::abs ((float) m / anchorTau - 1.0f) > 0.018f) return false;   // pas plus de 30 cents de la note identifiee
        float t = (float) m; const float a = dB[m - 1], b = dB[m], c = dB[m + 1], den = a - 2 * b + c;
        if (std::abs (den) > 1e-9f) t += std::clamp (0.5f * (a - c) / den, -0.5f, 0.5f);
        freq = smoothMix (dsr / t); conf = 1.0f - dB[m]; lastTau = m;
#ifdef SYN_DEBUG
        std::printf ("   guide diff %.1f d %.2f\n", freq, dB[m]);
#endif
        return true;
    }
    int fwOnset = 0; bool mixContext = false;
    // mediane glissante des 7 dernieres mesures quand la note se distingue mal des autres cordes (pas de tremblement)
    std::array<float, 7> mixHist {}; int mixN = 0;
    float smoothMix (float f)
    {
        mixHist[(size_t) (mixN++ % 7)] = f;
        const int k = std::min (mixN, 7);
        float tmp[7]; for (int i = 0; i < k; ++i) tmp[i] = mixHist[(size_t) i];
        std::sort (tmp, tmp + k);
        return tmp[k / 2];
    }
    float Dpre[kTauCap + 2] {}, Dnew[kTauCap + 2] {}, DnewF[kTauCap + 2] {}; float EnewF = 0.0f; float Epre = 0.0f, Enew = 0.0f, curTauAtOnset = 0.0f, anchorTau = 0.0f; bool preReady = false, diffMode = false;
    long diffStart = 0; int lastChoice = 0, lastCand = 0;

    // affinage a pleine resolution de la note identifiee par la difference (memes fenetres avant / apres l'attaque)
    float refineDiff (float lag0, long postDec)
    {
        const int L0 = (int) std::lround (lag0), span = std::min (dec * 2 + 1, 31);
        const long postFull = postDec * dec - (long) (0.001f * sr);
        const int win = (int) std::min<long> (std::clamp (2 * L0, 256, 2048), postFull - L0 - span - 2);
        const long back = postDec * dec + (long) (0.003f * sr);             // fin de la fenetre d'avant l'attaque
        if (win < 128 || back + win + L0 + span + 4 >= kFBuf) return sr / lag0;
        float dv[64]; const int n = 2 * span + 1; int bestI = -1, zeros = 0; float best = 1e30f;
        for (int k = 0; k < n; ++k)
        {
            const int L = L0 - span + k;
            if (L < 2) { dv[k] = 1e30f; continue; }
            float sNow = 0, sPre = 0, eNow = 0;
            for (int j = 0; j < win; ++j)
            {
                const float a = fbuf[(size_t) ((fw - 1 - j) & (kFBuf - 1))], b = fbuf[(size_t) ((fw - 1 - j - L) & (kFBuf - 1))];
                const float c = fbuf[(size_t) ((fw - 1 - back - j) & (kFBuf - 1))], e = fbuf[(size_t) ((fw - 1 - back - j - L) & (kFBuf - 1))];
                sNow += (a - b) * (a - b); sPre += (c - e) * (c - e); eNow += a * a + b * b;
            }
            dv[k] = eNow > 0 ? std::max (0.0f, sNow - sPre) / eNow : 1.0f;
            if (dv[k] <= 0.0f) ++zeros;
            if (dv[k] < best) { best = dv[k]; bestI = k; }
        }
#ifdef SYN_DEBUG
        std::printf ("   refineDiff L0 %d win %d zeros %d bestI %d/%d\n", L0, win, zeros, bestI, n);
#endif
        if (zeros > 2) return refine (lag0);                                // l'ancienne note s'est arretee (meme corde) : affinage direct
        if (bestI <= 0 || bestI >= n - 1) return refine (lag0);
        const float a = dv[bestI - 1], b = dv[bestI], c = dv[bestI + 1], den = a - 2 * b + c;
        const float L = (float) (L0 - span + bestI) + (std::abs (den) > 1e-12f ? std::clamp (0.5f * (a - c) / den, -0.5f, 0.5f) : 0.0f);
        return sr / L;
    }

    // affinage a pleine resolution : difference normalisee autour de la periode grossiere, minimum parabolique
    float refine (float lag0)
    {
        const int L0 = (int) std::lround (lag0), span = std::min (dec * 2 + 1, 31);
        const int win = std::clamp (std::max (2 * L0, (int) (0.018f * sr)), 256, 2048);   // ~18 ms minimum : moins de bruit sur la justesse
        if (L0 + span + win + 2 >= kFBuf) return sr / lag0;
        float dv[64]; const int n = 2 * span + 1;
        int bestI = -1; float best = 1e30f;
        for (int k = 0; k < n; ++k)
        {
            const int L = L0 - span + k;
            if (L < 2) { dv[k] = 1e30f; continue; }
            float s = 0, e = 0;
            for (int j = 0; j < win; ++j)
            {
                const float a = fbuf[(size_t) ((fw - 1 - j) & (kFBuf - 1))], b = fbuf[(size_t) ((fw - 1 - j - L) & (kFBuf - 1))];
                s += (a - b) * (a - b); e += a * a + b * b;
            }
            dv[k] = e > 0 ? s / e : 1.0f;
            if (dv[k] < best) { best = dv[k]; bestI = k; }
        }
        if (bestI <= 0 || bestI >= n - 1) return sr / lag0;
        const float a = dv[bestI - 1], b = dv[bestI], c = dv[bestI + 1], den = a - 2 * b + c;
        const float L = (float) (L0 - span + bestI) + (std::abs (den) > 1e-12f ? std::clamp (0.5f * (a - c) / den, -0.5f, 0.5f) : 0.0f);
        return sr / L;
    }

    float sr = 48000, dsr = 12000, expTau = 0;
    int dec = 4, cnt = 0, hopCnt = 0, w = 0, tauMax = 400, lastTau = 0;
    long written = 0, onsetWritten = 0;
    bool shortWin = false, identifying = false, identified = false; int shortHold = 0;
    Svf aa1, aa2, hp;
    std::vector<float> buf, d, fbuf; int fw = 0;
    float freq = 0, conf = 0;
};

struct Params
{
    float inGain = 1, outGain = 1, mix = 1;
    bool  synthOn = true; float synthMix = 1; int engine = 0; int int1 = 7; int int2 = 12; bool int2On = true;
    bool  distOn = false; float distGain = 0.4f; int distMode = 0; bool distPre = true, distPost = false;
    bool  modOn = false; float modDepth = 0.3f, modMix = 0.5f;
    bool  ringOn = false; float ringHz = 440, ringMix = 0.5f; bool ringTrack = false;   // TRACK : porteuse = note jouee x rapport
    bool  crushOn = false; float crushHz = 44100, crushBits = 24;
    bool  verbOn = false; float verbMs = 300, verbMix = 0.3f;
    int   order = 0;          // 0 C R V, 1 C V R, 2 R C V, 3 R V C, 4 V C R, 5 V R C
    bool  octOn = false; float oct2 = 0, oct1 = 0.7f, octUp = 0;   // octaver : niveaux -2 / -1 / +1
    float gateDb = -60.0f;                                        // noise gate : seuil de -90 a -20 dBFS (en dessous de -90,5 : coupe)
    // 1.9.0 : nappes, drones, pads, arpegiateur
    float swell = 0.0f;                                           // SWELL 0..1 (0 = coupe, puis 30 ms a 4 s)
    bool  padHold = false, padDrone = false, arpOn = false;
    bool  droneTexture = true;
    float droneSec = 10.0f;                                       // TEXTURE : duree de chaque note empilee (s)                                    // DRONE : TEXTURE (bourdon vivant) ou NOTE (note tenue + octave)
    int   arpPattern = 0, arpOct = 1, arpRate = 4, arpTempo = 0;  // arpTempo 0 = tempo du projet, sinon 40..240 BPM
    float arpGate = 0.55f, arpSwing = 0.0f;                       // duree des notes (part du pas), swing 0..1
    int   arpLength = 8; bool arpStepInterval = false;           // motif STEPS : longueur, mode intervalle (sinon degres)
    std::uint32_t arpSteps[16] {};                                // pas programmes (pad::ArpStep::pack)
    bool  verbBloom = false;
    // tempo de l'hote (rempli par le processeur a chaque bloc)
    double hostPpq = 0.0; float hostBpm = 0.0f; bool hostPlaying = false;
    bool  active = true;
};

inline void orderOf (int order, int out[3])
{
    static const int perms[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
    const auto& p = perms[std::clamp (order, 0, 5)];
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
}
inline int orderIndex (const int o[3])
{
    for (int i = 0; i < 6; ++i) { int t[3]; orderOf (i, t); if (t[0] == o[0] && t[1] == o[1] && t[2] == o[2]) return i; }
    return 0;
}
// ------------------------------------------------------------------ moteur complet
class Engine
{
public:
    void prepare (double sampleRate, int maxBlock)
    {
        sr = (float) sampleRate;
        tracker.prepare (sampleRate);
        for (auto& v : voices) v.reset ((float) rand01());
        envFast = envSlow = 0; amp = 0; lvlPeak = lvl = 0; gateOn = false; synDc[0].reset(); synDc[1].reset(); fEnv = 0; logF = std::log2 (110.0f); logFTarget = logF; haveNote = false;
        holdN = 0; waitN = 0; onsetN = 0; candVotes = 0; candLog = 0;
        armN = (int) (0.2f * (float) sampleRate); pickWarm = (int) (0.03f * (float) sampleRate);
        strongPick = false; pickAge = 1 << 20; fillMaxN = (int) (0.050f * sr); pickConfirmN = (int) (0.004f * sr); pickRef = 0.0f;
        slope = lead = 0.0f; slopeC = 1.0f - std::exp (-1.0f / (0.012f * (float) sampleRate)); leadC = 1.0f - std::exp (-1.0f / (0.004f * (float) sampleRate));
        polyFillN = (int) (0.025f * sr);
        polyLp[0].reset(); polyLp[1].reset(); polyPk = polyLv = 0.0f; ringNoteHz = 110.0f;
        polyAtkC = std::exp (-1.0f / (0.001f * sr)); polyRelC = std::exp (-1.0f / (0.030f * sr)); polySmC = 1.0f - std::exp (-1.0f / (0.004f * sr));
        dvLp[0].setHz (900.0f, sr); dvLp[1].setHz (900.0f, sr); dvLp[0].reset(); dvLp[1].reset(); dvEnv = 0.0f; dvRelC = std::exp (-1.0f / (0.020f * sr)); dvCol[0].reset(); dvCol[1].reset(); dvColEng = -1;
        fillAmt = 0.0f; fillUpC = 1.0f - std::exp (-1.0f / (0.0005f * sr)); fillDnC = 1.0f - std::exp (-1.0f / (0.006f * sr));
        inHp.set (15.0f, 0.7f, sr); onHp.set (1800.0f, 0.7f, sr); hfFast = hfSlow = 0; hfRing.fill (0.0f); lfRing.fill (0.0f); lfFast = lfSlow = 0; hfPos = hfTick = 0;
        const int maxD = (int) (sr * 1.15f) + 8;
        for (int c = 0; c < 2; ++c)
        {
            verbBuf[c].assign ((size_t) maxD + 1, 0.0f);
            for (int i = 0; i < 4; ++i) ap[c][i].prepare ((int) (sr * apMs[c][i] * 0.001f));
            vHp[c].set (180.0f, 0.7f, sr); vLp[c].set (7000.0f, 0.6f, sr);
        }
        verbW = 0;
        std::uint32_t seed = 0x5eed1234u;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < kTaps; ++i)
            {
                seed = seed * 1664525u + 1013904223u;
                tapPos[c][i] = ((float) i + 0.15f + 0.7f * (float) ((seed >> 8) & 0xffff) / 65535.0f) / (float) kTaps;
                seed = seed * 1664525u + 1013904223u;
                tapLfoPh[c][i] = (float) ((seed >> 8) & 0xffff) / 65535.0f;
            }
        crushPh = 0; crushHold[0] = crushHold[1] = 0; ringPh = 0;
        for (auto& dd : dcPre) dd.reset();
        for (auto& l : lpPre) l.reset();
        prepareOversampling();
        curEng = wantEng = 0; engXf = 1.0f;
        sMix.reset (sr, 0.03f, 1.0f); sSynMix.reset (sr, 0.03f, 1.0f); sIn.reset (sr, 0.03f, 1.0f); sOut.reset (sr, 0.03f, 1.0f);
        sDist.reset (sr, 0.03f, 0.4f); sModD.reset (sr, 0.05f, 0.3f); sModM.reset (sr, 0.03f, 0.5f);
        sRingHz.reset (sr, 0.03f, 440.f); sRingM.reset (sr, 0.03f, 0.5f); sCrHz.reset (sr, 0.03f, 44100.f); sBits.reset (sr, 0.03f, 24.f);
        sVerbMs.reset (sr, 0.08f, 300.f); sVerbM.reset (sr, 0.03f, 0.3f); sActive.reset (sr, 0.015f, 1.0f);
        for (auto& g : modOnG) g.reset (sr, 0.01f, 0.0f);
        for (auto& g : voiceGain) g.reset (sr, 0.02f, 1.0f);
        octBank.prepare (sr, std::max (64, maxBlock)); octBuf.assign ((size_t) std::max (64, maxBlock) + 8, 0.0f);
        for (auto& v : octOut) v.assign ((size_t) std::max (64, maxBlock) + 8, 0.0f);
        octRun = false;
        ngEnv = 0.0f; ngOpen = false; ngHold = 0; ngDb = -100.0f; ngThr = -60.0f; ngHp1.reset(); ngHp2.reset(); ngHp1.setHz (40.0f, sr); ngHp2.setHz (40.0f, sr);
        octG.reset (sr, 0.01f, 0.0f); sOct2.reset (sr, 0.03f, 0.0f); sOct1.reset (sr, 0.03f, 0.0f); sOctU.reset (sr, 0.03f, 0.0f);
        inPeak = outPeak = 0.0f;
        holdPad.prepare (sr, 0x1234u); dronePad.prepare (sr, 0x5678u); droneTex.prepare (sr, 0x7531u); for (auto& T : texN) T = TexNote(); texGain = 1.0f; arpSyn.prepare (sr, 0x9abcu); bloom.prepare (sr);
        holdState = droneState = 0; capTarget = 0; capLeft = 0; bankRunN = 0; nHeld = 0; droneF = 0.0f;
        swPh = 1.0f; liveDuck = 0.0f; arpLast = -1; arpSeqPos = 0; arpFree = 0.0; arpHadNotes = false; nArpSet = 0; arpVoiceRR = 0; bloomX = 0.0f;
        holdWas = droneWas = false; arpRng = 0x2468aceu;
    }
    static float swellSeconds (float v) { return v < 0.02f ? 0.0f : 0.03f * std::pow (4.0f / 0.03f, (v - 0.02f) / 0.98f); }
    int heldCount() const { return nHeld; } int holdStateNow() const { return holdState; } int droneStateNow() const { return droneState; }

    float inPeak = 0.0f, outPeak = 0.0f;
    int curEng = 0, wantEng = 0; float engXf = 1.0f;
    static float softLimit (float x)
    {
        const float a = std::abs (x), k = 0.79f;                          // genou a -2 dBFS, plafond 0 dBFS
        if (a <= k) return x;
        const float y = k + (1.0f - k) * std::tanh ((a - k) / (1.0f - k));
        return x < 0.0f ? -y : y;
    }
    float trackedHz() const { return haveNote ? std::exp2 (logF + lead) : 0.0f; }
    float synthLevel() const { return amp; }
    bool trackerBusy() const { return tracker.busy(); }
    float dbgLvl() const { return lvl; } float gateGain() const { return ng; } bool gateOpen() const { return ngOpen || ngOff; }

    void process (float* const* io, int numCh, int n, const Params& p)
    {
        sMix.target (p.mix); sSynMix.target (p.synthMix); sIn.target (p.inGain); sOut.target (p.outGain);
        sDist.target (p.distGain); sModD.target (p.modDepth); sModM.target (p.modMix);
        sRingHz.target (p.ringHz); sRingM.target (p.ringMix); sCrHz.target (std::min (p.crushHz, 44100.0f)); sBits.target (p.crushBits);
        sVerbMs.target (p.verbMs); sVerbM.target (p.verbMix); sActive.target (p.active ? 1.0f : 0.0f);
        octG.target (p.octOn ? 1.0f : 0.0f); sOct2.target (p.oct2); sOct1.target (p.oct1); sOctU.target (p.octUp);
        modOnG[0].target (p.modOn ? 1.0f : 0.0f);
        modOnG[1].target (p.synthOn ? 1.0f : 0.0f);
        if (p.verbOn && onG[3].want < 0.5f && onG[3].v <= 0.0f) clearVerb();     // rallumage apres coupure complete : pas d'echo fantome
        onG[0].set (p.distOn); onG[1].set (p.ringOn); onG[2].set (p.crushOn); onG[3].set (p.verbOn);
        voiceGain[0].target (1.0f);
        voiceGain[1].target (p.engine == 4 ? 1.0f : 0.0f);
        voiceGain[2].target (p.engine == 4 && p.int2On ? 1.0f : 0.0f);
        int ord[3]; orderOf (p.order, ord);
        wantEng = std::clamp (p.engine, 0, 5);
        const EngineSpec& es = spec (curEng);
        const bool sustainHi = curEng == 2 || curEng == 3;
        if (dvColEng != curEng)
        {
            static const float colHz[6] = { 1500.0f, 2400.0f, 3600.0f, 3000.0f, 3000.0f, 3000.0f };   // Deep sombre ... Solo brillant
            dvCol[0].setHz (colHz[curEng], sr); dvCol[1].setHz (colHz[curEng] * 1.6f, sr); dvColEng = curEng;
        }
        const float xfStep = 1.0f / (0.008f * sr);
        const float atkC = std::exp (-1.0f / (es.attack * sr)), relC = std::exp (-1.0f / (es.release * sr));
        const float fEnvC = std::exp (-1.0f / (es.filterDecay * sr));
        const float lvlAtkC = std::exp (-1.0f / (0.001f * sr)), lvlRelC = std::exp (-1.0f / (0.030f * sr)), lvlSmC = 1.0f - std::exp (-1.0f / (0.004f * sr));
        const float cutC = std::exp (-1.0f / ((curEng == 3 ? 0.015f : 0.0025f) * sr));                 // nouvelle attaque : l'ancienne note se tait en ~5 ms
        const float glideC = 1.0f - std::exp (-1.0f / (0.0025f * sr));
        const float fineC = 1.0f - std::exp (-1.0f / (0.008f * sr));
        const float steadyC = 1.0f - std::exp (-1.0f / (0.025f * sr));        // 2,5 ms : bends et vibrato suivis sans retard audible
        const float slowC = 1.0f - std::exp (-1.0f / (0.030f * sr));
        const float hfShortC = 1.0f - std::exp (-1.0f / (0.003f * sr));
        const int hfTickLen = std::max (1, (int) (sr * 0.0007f));
        const int waitMax = (int) (0.110f * sr), holdMax = (int) (0.080f * sr), onsetMax = (int) (0.050f * sr);

        float* L = io[0]; float* R = numCh > 1 ? io[1] : nullptr;
        // octaver : le banc de filtres traite tout le bloc d'avance (meme signal que l'analyse : guitare apres INPUT)
        {
            const bool padNeed = p.padHold || p.padDrone || p.arpOn || holdState != 0 || droneState != 0;
            const bool polyNeed = wantEng == 5 || curEng == 5 || padNeed;
            octBank.polyOn = polyNeed;
            const bool want = p.octOn || octG.v > 0.0f || polyNeed;
            if (want && ! octRun) { octBank.reset(); bankRunN = 0; }
            octRun = want;
            octBank.setSwell (swellSeconds (p.swell));
            if (octRun)
            {
                const int m = std::min (n, (int) octBuf.size() - 8);
                Smooth g = sIn;
                for (int i = 0; i < m; ++i) octBuf[(size_t) i] = 0.5f * (L[i] + (R ? R[i] : L[i])) * g.next();
                float* o[4] = { octOut[0].data(), octOut[1].data(), octOut[2].data(), octOut[3].data() };
                octBank.process (octBuf.data(), m, 0.0f, o);
                bankRunN += m;
                for (int v = 0; v < 4; ++v) std::fill (octOut[v].begin() + m, octOut[v].end(), 0.0f);
            }
        }
        padBlock (p, n);
        // noise gate : seuil de -90 a -20 dBFS, potard au minimum = coupe
        ngOff = p.gateDb <= -90.5f;
        ngThrT = std::clamp (p.gateDb, -90.0f, -20.0f);
        const float ngEnvRel = std::exp (-1.0f / (0.009f * sr)), ngThrC = std::exp (-1.0f / (0.020f * sr));
        const float ngAtkC = std::exp (-1.0f / (0.0003f * sr)), ngRelC = std::exp (-1.0f / (0.120f * sr));
        const int ngHoldN = (int) (0.050f * sr);
        for (int i = 0; i < n; ++i)
        {
            const float rawL = L[i], rawR = R ? R[i] : L[i];
            const float active = sActive.next();
            const float gIn = sIn.next();
            const float xl = rawL * gIn, xr = rawR * gIn;
            const float x = 0.5f * (xl + xr);                                   // signal analyse (suivi, attaques)
            inPeak = std::max (inPeak * 0.9995f, std::max (std::abs (xl), std::abs (xr)));

            // ---- enveloppe de la corde et detection d'attaque
            const float ax = std::abs (inHp.hp (x));
            envFast += (ax > envFast ? 0.30f : 0.0012f) * (ax - envFast);
            envSlow += slowC * (envFast - envSlow);
            // attaque du mediator : bouffee d'aigus (> 1,8 kHz), visible meme quand la note precedente sonne encore fort
            // energie des aigus sur ~3 ms, comparee au MAXIMUM des 8 a 40 ms precedentes : les battements de cordes
            // qui sonnent ensemble ne declenchent rien, seul un vrai coup de mediator (bouffee d'aigus) passe
            const float ah = onHp.hp (x);
            hfFast += hfShortC * (ah * ah - hfFast);
            lfFast += hfShortC * (x * x - lfFast);                              // meme mesure sur tout le spectre (cordes graves)
            if (++hfTick >= hfTickLen)
            {
                hfTick = 0; hfRing[(size_t) hfPos] = hfFast; lfRing[(size_t) hfPos] = lfFast; hfPos = (hfPos + 1) % kHfRing;
                float mx = 0.0f, ml = 0.0f;
                for (int k = 12; k < kHfRing; ++k)
                {
                    const size_t q = (size_t) ((hfPos - 1 - k + 2 * kHfRing) % kHfRing);
                    mx = std::max (mx, hfRing[q]); ml = std::max (ml, lfRing[q]);
                }
                hfSlow = mx; lfSlow = ml;
            }
            const bool pick = (envFast > 0.003f && envFast > 1.9f * envSlow + 0.0015f)
                           || (hfFast > 2.0e-6f && hfFast > 2.0f * hfSlow + 1.0e-6f)
                           || (lfFast > 1.0e-5f && lfFast > 1.8f * lfSlow + 2.0e-6f);
            if (pickWarm > 0) --pickWarm;
            if (pick && onsetN == 0 && pickWarm == 0)                             // pas d'attaque sur l'arrivee du signal au chargement
            {
                // nouvelle attaque : la note en cours continue (legato) jusqu'a l'identification de la nouvelle note ;
                // si rien ne sonnait, le synthe attend la hauteur en silence (aucune note fausse au demarrage)
                onsetN = onsetMax; candVotes = 0;
                // vrai coup de mediator (forte montee) ou simple frottement / effleurement de corde : seul un vrai coup
                // coupe la note en cours et laisse passer l'attaque de la guitare
                strongPick = envFast > 2.4f * envSlow + 0.002f || hfFast > 3.0f * hfSlow + 2.0e-6f || lfFast > 2.6f * lfSlow + 4.0e-6f;
                pickRef = envSlow;                                              // niveau d'avant l'attaque (pour la confirmer juste apres)
                pickAge = 0;
                waitN = (haveNote && gateOn && amp > 0.0005f) ? 0 : waitMax;     // une note sonne : elle continue jusqu'a l'identification
#ifdef SYN_DEBUG
                std::printf ("  pick env %.4f/%.4f hf %.4f/%.4f\n", envFast, envSlow, hfFast, hfSlow);
#endif
                tracker.onset();
                if (strongPick) swPh = 0.0f;                                     // SWELL : chaque note jouee repart de zero
                envSlow = envFast; hfRing.fill (hfFast); lfRing.fill (lfFast);                             // nouvelle reference : une seule detection par coup de mediator
            }
            // l'attaque est souvent detectee sur son tout premier clic (aigus, infra-grave), avant que la corde ait monte :
            // on la confirme pendant 4 ms d'apres le niveau d'avant l'attaque (corde grave : avant, ni attaque transmise
            // ni bascule de note, jusqu'a 36 ms de silence au debut d'une note grave en synthe seul)
            if (! strongPick && pickAge < pickConfirmN && envFast > 2.4f * pickRef + 0.002f) { strongPick = true; swPh = 0.0f; }
            if (onsetN > 0) --onsetN;

            // ---- suivi de hauteur
            //  - bends, vibrato, slides : petits ecarts acceptes a chaque analyse (~1,5 ms), suivis en continu ;
            //  - nouvelle note (attaque) : on ignore l'analyse tant que l'ancienne note la remplit (9 ms), puis deux
            //    estimations concordantes et la note demarre directement a la bonne hauteur (pas de glissement) ;
            //  - legato (hammer-on, pull-off) : saut confirme par 3 analyses ; saut d'octave sans attaque : 30 ms.
            tracker.setExpected (haveNote && waitN == 0 ? std::exp2 (logFTarget) : 0.0f);
            if (tracker.push (x))
            {
                const float f = tracker.frequency(), c = tracker.confidence();
                const bool ident = tracker.takeIdentified();                    // la note qui vient d'etre jouee, identifiee
                const float lf = f > 1.0f ? std::log2 (f) : 0.0f;
                const float jump = std::abs (lf - logFTarget);
                if (f > 19.0f && f < 1650.0f && c > 0.44f && envFast > 0.0008f)
                {
                    if (std::abs (lf - candLog) < 0.04f) ++candVotes; else candVotes = 1;
                    candLog = lf;
                    const bool newNote = ident || ! haveNote;
                    int need = 1;
                    if (! newNote && waitN > 0) need = 2;                         // attaque sans identification (tres grave) : 2 analyses concordantes
                    else if (! newNote && jump > 0.06f)
                    {
                        // changement sans attaque : legato (hammer-on, pull-off) ou glissement ; les sauts d'octave et les
                        // descentes de plus de 4 demi-tons (periode commune de cordes qui sonnent ensemble) doivent durer
                        const bool octave = std::abs (jump - 1.0f) < 0.07f || std::abs (jump - 2.0f) < 0.07f;
                        const bool farDown = lf < logFTarget - 0.34f;
                        need = jump <= 0.26f ? 2 : (octave || farDown ? 30 : 8);
                    }
                    if (candVotes >= need)
                    {
                        if (newNote || waitN > 0 || jump > 0.06f) { logF = lf; slope = lead = 0.0f; }   // la note change d un coup, sans glissement
                        // claquement de filtre sur la note jouee, dose par la force de l'attaque (comme la velocite d'un
                        // clavier) : une note effleuree s'ouvre peu, une attaque franche claque
                        if (ident) { fEnv = 0.45f + 0.55f * std::min (1.0f, envFast * 4.0f); noteMax = envFast; }
#ifdef SYN_DEBUG
                        if (std::abs (lf - logFTarget) > 0.5f) std::printf ("  SAUT %.1f -> %.1f Hz ident %d newNote %d waitN %d votes %d need %d busy %d\n", std::exp2 (logFTarget), f, (int) ident, (int) newNote, waitN, candVotes, need, (int) tracker.busy());
#endif
                        logFTarget = lf; haveNote = true; holdN = holdMax; waitN = 0;
                        if (newNote) candVotes = 0;
                    }
                }
            }
            if (waitN > 0 && --waitN == 0) {}                                  // pas de nouvelle hauteur en 30 ms : on garde l'ancienne
            if (holdN > 0) --holdN;
            // justesse : petits ecarts (bruit d'analyse, < 1/3 de demi-ton) lisses sur ~12 ms, vrais mouvements suivis en 2,5 ms
            {
                const float dl = logFTarget - logF;
                const float adl = std::abs (dl);
                // fin de note (niveau < -20 dB sous la crete de la note) : la mesure devient bruitee, on lisse jusqu'a 30 cents
                noteMax = std::max (noteMax * 0.99999f, envFast);
                const bool tail = envFast < 0.1f * noteMax;
                const float prevLogF = logF;
                logF += dl * (tail && adl < 0.025f ? steadyC : (adl < 0.004f ? fineC : glideC));   // grain d'analyse lisse ; slides, bends suivis en 2,5 ms
                // slides et bends : l'analyse a ~8 ms de retard ; quand la hauteur file regulierement dans un sens, on anticipe
                // ce retard (pente lissee x 8 ms, au plus 40 cents) : le synthe suit le doigt au lieu de trainer derriere
                const float sl = (logF - prevLogF) * sr;                         // octaves / s
                slope += slopeC * (sl - slope);
                const float want = std::abs (slope) > 0.4f && ! tail ? std::clamp (slope * 0.007f, -0.03f, 0.03f) : 0.0f;
                lead += leadC * (want - lead);
            }

            // amplitude : suit l'attaque et le sustain de la corde ; muette tant que la nouvelle hauteur n'est pas connue
            // niveau de la corde sans ondulation (crete 1 ms / 30 ms puis lissage 4 ms), compresse en douceur :
            // une attaque forte ne fait plus saturer la suite de la chaine, une note douce reste presente
            lvlPeak = ax > lvlPeak ? ax + (lvlPeak - ax) * lvlAtkC : ax + (lvlPeak - ax) * lvlRelC;
            lvl += lvlSmC * (lvlPeak - lvl);
            // SOLO et STRINGS tiennent davantage (lead qui chante, nappe), comme le sustain des pedales synthe : +4 dB sur
            // la fin de la note, meme niveau sur une attaque franche ; DEEP, VINTAGE et HARMONY gardent le pince de la corde
            const float lvlC = sustainHi ? 0.58f * (1.0f - std::exp (-6.0f * lvl)) : 0.75f * (1.0f - std::exp (-3.5f * lvl));
            // ---- NOISE GATE (potard GATE, facon NGATE en mode HARD) : detecteur de crete sur la guitare, seuil a hysteresis
            // de 4 dB, maintien 50 ms, ouverture instantanee (0,3 ms), fermeture en fondu (120 ms) vers le silence complet
            {
                const float dv = std::abs (ngHp2.hp (ngHp1.hp (x)));
                ngEnv = dv > ngEnv ? dv : dv + (ngEnv - dv) * ngEnvRel;
                ngThr = ngThrT + (ngThr - ngThrT) * ngThrC;
                float tdb = 0.0f;
                if (ngOff) { ngOpen = true; ngHold = ngHoldN; }
                else
                {
                    const float envDb = 20.0f * std::log10 (ngEnv + 1.0e-9f);
                    if (envDb > ngThr) { ngOpen = true; ngHold = ngHoldN; }
                    else if (ngOpen && envDb < ngThr - 4.0f) { if (ngHold > 0) --ngHold; else ngOpen = false; }
                    if (! ngOpen) tdb = -100.0f;
                }
                ngDb = tdb + (ngDb - tdb) * (tdb > ngDb ? ngAtkC : ngRelC);
                ng = ngDb <= -99.0f ? 0.0f : std::pow (10.0f, 0.05f * ngDb);
            }
            // porte du synthe avec hysteresis : la fin de note s'eteint proprement au lieu de crachoter autour du seuil ;
            // le synthe ne demarre (ou ne repart) que sur une attaque : un ronflement ou un souffle stable ne joue jamais
            if (! haveNote || (! ngOpen && ngDb < -20.0f)) gateOn = false;
            else if (! gateOn && pickAge < armN && (holdN > 0 || lvl > 0.0030f)) gateOn = true;
            else if (lvl < 0.0014f) gateOn = false;
            // nouvelle attaque pendant qu'une note sonne : l'ancienne note se tait en ~5 ms (jamais sa hauteur sur la
            // nouvelle attaque), l'attaque de la guitare comble le temps d'identification, puis la nouvelle note part
            const bool swapping = strongPick && haveNote && curEng != 3 && tracker.busy();
            if (pickAge < 1 << 20) ++pickAge;
            const float target = (gateOn && waitN == 0) ? lvlC * (swapping ? kDuck : 1.0f) : 0.0f;
            amp = target > amp ? target + (amp - target) * atkC : target + (amp - target) * ((waitN > 0 || swapping) ? cutC : relC);
            fEnv *= fEnvC;

            // ---- synthe
            float synL = 0.0f, synR = 0.0f;
            // SWELL facon Slow Gear : montee de volume en cosinus sureleve, relancee a chaque note jouee
            float swG = 1.0f;
            if (swInc > 0.0f) { swPh = std::min (1.0f, swPh + swInc); swG = 0.5f - 0.5f * std::cos (kPi * swPh); }
            const float synOn = modOnG[1].next();
            const float modG = modOnG[0].next();
            const float depth = sModD.next() * modG;
            const float mmRaw = sModM.next() * modG;
            float vg[3]; for (int v = 0; v < 3; ++v) vg[v] = voiceGain[(size_t) v].next();
            if (wantEng != curEng) { engXf -= xfStep; if (engXf <= 0.0f) { engXf = 0.0f; curEng = wantEng; for (auto& v : voices) v.clearFilters(); } }
            else if (engXf < 1.0f) engXf = std::min (1.0f, engXf + xfStep);
            const int eng = curEng;
            if (eng == 5)
            {
                // ---- POLY (facon Boss SY / EHX 9) : une scie par corde qui sonne, calee sur la phase de la corde par le
                // banc de filtres (aucune detection de note : accords, arpeges laisses sonner, bends exacts) ; filtre
                // passe-bas commun qui s'ouvre avec le jeu, compression douce comme les autres moteurs
                const float raw = octRun ? octOut[3][(size_t) i] : 0.0f;
                const float ar = std::abs (raw);
                polyPk = ar > polyPk ? ar + (polyPk - ar) * polyAtkC : ar + (polyPk - ar) * polyRelC;
                polyLv += polySmC * (polyPk - polyLv);
                const float lv = polyLv * kPolyCal;                              // niveau comparable a celui de la corde
                const float tgt = 0.75f * (1.0f - std::exp (-3.5f * lv));
                const float g = tgt / (polyLv + 1.0e-5f);
                const float fc = 500.0f + 7500.0f * std::sqrt (std::min (1.0f, tgt / 0.55f));   // plus brillant quand on attaque
                if ((i & 7) == 0) { polyLp[0].set (fc, 0.62f, sr); polyLp[1].set (fc * 1.25f, 0.55f, sr); }
                const float y = polyLp[1].lp (polyLp[0].lp (raw)) * g * 0.55f * synOn * engXf;   // SWELL : note par note dans le banc
                synL = y; synR = y;
            }
            else if (synOn > 0.0001f && haveNote && amp > 1.0e-6f)
            {
                // desaccord des copies anime par un LFO lent (0,37 Hz, +/-25 %) : chorus vivant, sans battement fige
                modLfo += 0.37f / sr; if (modLfo >= 1.0f) modLfo -= 1.0f;
                // copies desaccordees discretes (14 cents max) : l'ampleur vient du chorus BBD plus bas
                const float det = std::exp2 (depth * 14.0f / 1200.0f * (1.0f + 0.25f * std::sin (kTwoPi * modLfo)));
                const float mm = 0.5f * mmRaw;                                  // suit l'interrupteur en fondu : pas de saut
                const float semis[3] = { 0.0f, (float) p.int1, (float) p.int2 };
                float c = 0, fl = 0, sh = 0;
                for (int v = 0; v < 3; ++v)
                {
                    if (vg[v] < 0.0001f) continue;
                    const float f = std::exp2 (logF + lead + semis[v] / 12.0f);
                    float cc, ff, ss;
                    voices[(size_t) v].render (eng, f, det, mm > 0.0001f, sr, amp, fEnv, cc, ff, ss);
                    c += vg[v] * cc; fl += vg[v] * ff; sh += vg[v] * ss;
                }
                const float norm = eng == 4 ? (p.int2On ? 0.62f : 0.75f) : 1.0f;
                // copies identiques a la voix centrale (DEPTH a 0) : meme niveau qu'avec la modulation coupee
                const float comp = 1.0f + 0.40f * mm * std::min (1.0f, depth * 6.0f);   // copies qui battent : niveau moyen conserve
                synL = norm * comp * (c * (1.0f - 0.5f * mm) + fl * 0.5f * mm) * amp * synOn * engXf * swG;
                synR = norm * comp * (c * (1.0f - 0.5f * mm) + sh * 0.5f * mm) * amp * synOn * engXf * swG;
            }

            // attaque instantanee, facon Boss SY / EHX 9 : pendant les quelques ms ou la note est identifiee, le son vient
            // directement de la corde, transforme en onde de synthe (fondamentale isolee puis mise au carre, filtree comme
            // le moteur), avec un peu du clic du mediator ; il suit la corde a l'echantillon pres (aucune latence) puis se
            // fond dans l'oscillateur des que la hauteur est connue
            {
                const float y = dvLp[1].lp (dvLp[0].lp (x));
                const float ay = std::abs (y);
                dvEnv = ay > dvEnv ? ay : ay + (dvEnv - ay) * dvRelC;
                const float sq = std::tanh (5.0f * y / (dvEnv + 1.0e-5f));    // carre arrondi aux passages par zero de la corde
                const float col = dvCol[1].lp (dvCol[0].lp (sq));            // couleur du moteur
                const bool polyFill = curEng == 5 && strongPick && pickAge < polyFillN;      // POLY : le temps que les filtres s'etablissent
                const float fillT = ((strongPick && pickAge < fillMaxN && (waitN > 0 || (haveNote && tracker.busy())) && curEng != 3 && curEng != 5) || polyFill) && envFast > 0.002f ? 1.0f : 0.0f;
                fillAmt += (fillT > fillAmt ? fillUpC : fillDnC) * (fillT - fillAmt);
                if (fillAmt > 1.0e-4f)
                {
                    const float lf = std::max (lvlC, 0.75f * (1.0f - std::exp (-2.8f * envFast)));   // niveau immediat de la corde
                    const float d = 0.42f * lf * col * synOn * fillAmt * swG;  // meme niveau que la voix du synthe
                    synL += d + 0.30f * fillAmt * xl * synOn * swG; synR += d + 0.30f * fillAmt * xr * synOn * swG;
                }
            }
            // HOLD / ARP : le synthe joue en direct s'efface sous la nappe tenue ou l'arpege (fondu) ; le noise gate ne
            // s'applique qu'au synthe joue en direct : nappe, drone et arpege tenu continuent quand la guitare se tait
            liveDuck += duckC * (duckT - liveDuck);
            synL *= (1.0f - liveDuck) * ng; synR *= (1.0f - liveDuck) * ng;
            {
                float pl = 0.0f, pr = 0.0f;
                padSample (p, i, pl, pr);
                synL += pl * synOn; synR += pr * synOn;
            }
            synL = synDc[0].run (synL); synR = synDc[1].run (synR);
            // STRINGS : ensemble stereo integre, comme les string machines (Solina, ARP) : nappe large et mouvante
            {
                float el, er;
                ensemble.run (synL, synR, 0.65f, 0.9f, el, er);
                const float ew = curEng == 3 ? 0.75f * engXf : (curEng == 5 ? 0.45f * engXf : 0.0f);   // POLY : un peu de largeur
                if (ew > 0.0f) { synL = synL * (1.0f - 0.35f * ew) + 0.8f * ew * el; synR = synR * (1.0f - 0.35f * ew) + 0.8f * ew * er; }
            }
            // MODULATION : vrai chorus stereo facon BBD sur le synthe (profondeur = DEPTH, quantite = MIX)
            {
                float wl, wr;
                chorus.run (synL, synR, depth, 0.45f + 0.75f * depth, wl, wr);
                if (mmRaw > 1.0e-4f) { synL = synL * (1.0f - 0.30f * mmRaw) + 0.85f * mmRaw * wl; synR = synR * (1.0f - 0.30f * mmRaw) + 0.85f * mmRaw * wr; }
            }
            const float sm = sSynMix.next() * synOn;
            const float gl = xl * ng, gr = xr * ng;                             // guitare apres le noise gate
            float l = gl * (1.0f - sm) + synL * sm;
            float r = gr * (1.0f - sm) + synR * sm;
            // octaver polyphonique : ajoute aux deux canaux, avant les effets (distorsion, ring, bitcrush, reverb)
            {
                const float og = octG.next(), o2 = sOct2.next() * og, o1 = sOct1.next() * og, ou = sOctU.next() * og;
                if (octRun)
                {
                    const float o = 1.10f * o2 * octOut[0][(size_t) i] + 1.0f * o1 * octOut[1][(size_t) i] + 0.85f * ou * octOut[2][(size_t) i];
                    l += o * ng; r += o * ng;
                }
            }

            const float dg = sDist.next();
            const float dOn = onG[0].next();
            const float driveDb = 36.0f * dg, dGain = dbToGain (driveDb), dComp = 1.0f / (1.0f + 0.055f * driveDb);
            if (dOnSeen != (dOn > 0.0f) || (i & 31) == 0) { setDistTone (p.distMode, dg); dOnSeen = dOn > 0.0f; }
            if (dOn > 0.0f && p.distPre) { const float yl = shape (l, dGain, dComp, p.distMode, 0), yr = shape (r, dGain, dComp, p.distMode, 1); l += (yl - l) * dOn; r += (yr - r) * dOn; }

            const float crHz = sCrHz.next(), bits = sBits.next(), rHz = sRingHz.next(), rM = sRingM.next(), vMs = sVerbMs.next(), vM = sVerbM.next();
            const float gRing = onG[1].next(), gCr = onG[2].next(), gVerb = onG[3].next();
            for (int k = 0; k < 3; ++k)
            {
                switch (ord[k])
                {
                    case 0: if (gCr > 0.0f)   { float a = l, b = r; crush (a, b, crHz, bits); l += (a - l) * gCr; r += (b - r) * gCr; } break;
                    case 1: if (gRing > 0.0f) { const float car = std::sin (ringPh * kTwoPi); const float m = rM * gRing; l = l * (1 - m) + l * car * m; r = r * (1 - m) + r * car * m; } break;
                    case 2: if (gVerb > 0.0f)
                    {
                        float wl = 0.0f, wr = 0.0f;
                        if (p.verbBloom && bloomX == 0.0f) bloom.clear();               // pas d'ancienne queue au rallumage
                        bloomX += 0.0015f * ((p.verbBloom ? 1.0f : 0.0f) - bloomX);
                        if (bloomX < 1.0e-4f) bloomX = 0.0f; else if (bloomX > 0.9999f) bloomX = 1.0f;
                        if (bloomX < 1.0f) verb (l, r, vMs, wl, wr);
                        if (bloomX > 0.0f)
                        {
                            // BLOOM : grande reverb d'ambiance (1 a 20 s, FREEZE en butee)
                            float bl, br; bloom.run (l, r, vMs * 0.001f, bl, br);
                            wl += (bl - wl) * bloomX; wr += (br - wr) * bloomX;
                        }
                        const float m = vM * gVerb; l = l * (1.0f - 0.5f * m) + wl * m; r = r * (1.0f - 0.5f * m) + wr * m;
                    } break;
                    default: break;
                }
            }
            {
                // TRACK : la porteuse suit la note jouee (rapport musical choisi par FREQ) : le Ring Mod reste dans la
                // tonalite ; sans note, elle garde la derniere hauteur
                float hz = rHz;
                if (p.ringTrack)
                {
                    if (haveNote) ringNoteHz += 0.002f * (std::exp2 (logF) - ringNoteHz);
                    hz = ringNoteHz * ringRatio (rHz);
                }
                ringPh += std::min (0.45f * sr, hz) / sr; if (ringPh >= 1.0f) ringPh -= 1.0f;
            }

            if (dOn > 0.0f && p.distPost) { const float yl = shape (l, dGain, dComp, p.distMode, 2), yr = shape (r, dGain, dComp, p.distMode, 3); l += (yl - l) * dOn; r += (yr - r) * dOn; }

            const float m = sMix.next(), go = sOut.next();
            float ol = (gl * (1.0f - m) + l * m) * go;
            float orr = (gr * (1.0f - m) + r * m) * go;
            // bypass : entree rendue telle quelle (apres le limiteur, qui ne s'applique qu'au son traite)
            // limiteur doux de securite : rien ne depasse 0 dBFS vers les plugins suivants (transparent sous -2 dBFS)
            ol = softLimit (ol); orr = softLimit (orr);
            ol = rawL + (ol - rawL) * active; orr = rawR + (orr - rawR) * active;
            if (! std::isfinite (ol)) ol = 0;
            if (! std::isfinite (orr)) orr = 0;
            outPeak = std::max (outPeak * 0.9995f, std::max (std::abs (ol), std::abs (orr)));
            if (R) { L[i] = ol; R[i] = orr; } else L[i] = 0.5f * (ol + orr);
        }
    }

private:
    // ------------------------------------------------------------------ nappes, drones, arpegiateur (1.9.0)
    // HOLD (facon Boss SY-1 / EHX Superego en LATCH) : l'accord qui sonne (ou le prochain joue) est capture puis tenu
    // sans fin par de vrais oscillateurs ; le synthe joue en direct s'efface, la guitare seule joue par-dessus.
    // DRONE : la note la plus grave est tenue en bourdon (avec son octave), le synthe continue au-dessus.
    // ARP : arpege des notes qui sonnent (ou de l'accord tenu en HOLD), cale sur le tempo du projet ou un tempo choisi.
    static constexpr float kPadCal = 0.30f, kArpCal = 1.45f, kCapRef = 0.50f;
    float capLvl = 0.0f, dbgCapLvl = 0.0f, lvlRecent = 0.0f;
    void padBlock (const Params& p, int n)
    {
        const float swSec = swellSeconds (p.swell);
        // force du jeu des ~1,5 dernieres secondes (crete qui redescend lentement) : niveau de reference des captures
        lvlRecent = std::max (lvl, lvlRecent * std::exp (-(float) n / (1.5f * sr)));
        swInc = swSec > 0.0f ? 1.0f / (swSec * sr) : 0.0f;
        octbank::OctaveEngine::Note tmp[1];
        // fronts des interrupteurs
        if (p.padHold && ! holdWas) holdState = 1;
        if (! p.padHold && holdWas)
        {
            if (capTarget == 1) { octBank.captureEnd (tmp, 0); capTarget = 0; }
            holdState = 0; nHeld = 0;
            holdPad.releaseAll (std::clamp (1.5f * swSec, 0.35f, 6.0f));
        }
        if (p.padDrone && ! droneWas) droneState = 1;
        if (! p.padDrone && droneWas)
        {
            if (capTarget == 2) { octBank.captureEnd (tmp, 0); capTarget = 0; }
            droneState = 0;
            dronePad.releaseAll (std::clamp (1.5f * swSec, 1.2f, 8.0f));
            droneTex.releaseAll (std::clamp (2.0f * swSec, 2.5f, 10.0f));
            for (auto& T : texN) T.released = true;
        }
        texDur = p.droneSec;
        // changement de son pendant le drone : l'autre s'eteint en fondu et la note qui sonne est reprise
        if (p.padDrone && droneWas && p.droneTexture != droneTexWas)
        {
            if (p.droneTexture) dronePad.releaseAll (1.5f); else { droneTex.releaseAll (2.5f); for (auto& T : texN) T.released = true; }
            if (capTarget == 2) { octBank.captureEnd (tmp, 0); capTarget = 0; }
            droneState = 1;
        }
        droneTexWas = p.droneTexture;
        // TEXTURE : chaque nouveau coup de mediator ajoute les notes jouees au drone
        if (pickAge < lastPickSeen) texPickPending = true;
        if (pickAge > (int) (0.02f * sr)) texPickPending = texPickPending && strongPick;
        if (texPickPending && strongPick) { texPickPending = false; if (p.padDrone && p.droneTexture && droneState == 3) droneState = 1; }
        if (pickAge > (int) (0.05f * sr)) texPickPending = false;
        lastPickSeen = pickAge;
        texBlock (n);
        holdWas = p.padHold; droneWas = p.padDrone;
        // capture : une a la fois (HOLD d'abord)
        if (capTarget == 0) capTarget = holdState == 1 ? 1 : (droneState == 1 ? 2 : 0);
        if (capTarget != 0)
        {
            int& st = capTarget == 1 ? holdState : droneState;
            if (st == 1)
            {
                // le banc doit etre etabli (50 ms), une corde doit sonner, et pas d'attaque toute fraiche (la hauteur
                // d'une corde est trop haute pendant les ~60 premieres ms)
                const bool ready = octRun && bankRunN > (long) (0.15f * sr) && octBank.numNotes() > 0 && lvl > 0.002f && pickAge > (int) (0.06f * sr);
                if (ready) { octBank.captureBegin(); capLeft = (int) (0.06f * sr); st = 2; capLvl = lvlRecent; }
            }
            else if (st == 2)
            {
                capLeft -= n; capLvl = std::max (capLvl, lvlRecent);
                if (capLeft <= 0)
                {
                    octbank::OctaveEngine::Note nt[6];
                    const int k = octBank.captureEnd (nt, 6);
                    if (k == 0) st = 1;                                         // rien d'assez stable : on attend la suite
                    else { if (capTarget == 1) startHold (nt, k, swSec); else startDrone (nt, k, swSec, p.droneTexture); st = 3; capTarget = 0; }
                }
            }
            else capTarget = 0;
        }
        duckT = (p.arpOn || holdState == 3) ? 1.0f : 0.0f;
        duckC = 1.0f - std::exp (-1.0f / (std::max (0.04f, 0.35f * std::max (0.12f, swSec)) * sr));
        // notes de l'arpege
        if (p.arpOn)
        {
            if (holdState == 3 && nHeld > 0) { nArpSet = nHeld; for (int k = 0; k < nHeld; ++k) { arpSet[k] = heldF[k]; arpAge[k] = 0; } }
            else
            {
                // notes jouees : une note entre dans l'arpege apres 25 ms de presence stable (pas les residus d'attaque),
                // en sort apres 120 ms d'absence ; un harmonique d'une note plus forte n'est jamais une note
                const int nn = octBank.numNotes();
                const float amax = octBank.maxNoteA();
                const int spa = strongPick ? pickAge : (1 << 20);                 // age du dernier vrai coup de mediator (pas un bruit de frette)
                // niveau de reference des cordes (crete qui redescend comme une corde, ~15 dB/s) : les residus d'une corde presque eteinte
                // ou d'un bruit de frette ne deviennent jamais des notes
                arpAref = std::max (amax, arpAref * std::exp (-(float) n / (1.5f * sr)));
                for (auto& c : arpCand) c.seen = false;
                for (int j = 0; j < nn; ++j)
                {
                    const auto& q = octBank.note (j);
                    if (q.a < 0.08f * amax) continue;
                    const float lf = std::log2 (std::max (1.0f, q.f));
                    ArpCand* best = nullptr; float bd = 0.035f;
                    for (auto& c : arpCand) if (c.used) { const float d = std::abs (std::log2 (c.f) - lf); if (d < bd) { bd = d; best = &c; } }
                    // sous le niveau de reference, seule une note deja dans l'arpege continue (elle s'eteint avec sa corde)
                    if (q.a < 0.04f * arpAref && (best == nullptr || best->present < (int) (0.025f * sr))) continue;
                    if (! best) for (auto& c : arpCand) if (! c.used) { c = ArpCand(); c.used = true; c.anchor = lf; best = &c; break; }
                    if (! best)                                                   // plus de place : on remplace le plus vieux residu non confirme
                    {
                        ArpCand* victim = nullptr;
                        for (auto& c : arpCand) if (c.present < (int) (0.025f * sr) && ! c.seen && (! victim || c.absent > victim->absent)) victim = &c;
                        if (victim) { *victim = ArpCand(); victim->used = true; victim->anchor = lf; best = victim; }
                    }
                    if (! best) continue;
                    best->f = best->present > 0 ? std::exp2 (std::log2 (best->f) + 0.25f * (lf - std::log2 (best->f))) : q.f;   // hauteur lissee
                    best->a = q.a; best->seen = true;
                    // une note qui glisse (slide, bend large) ou un bruit de frette n'est pas une note stable : elle quitte
                    // l'arpege jusqu'a ce que sa hauteur se pose a nouveau (25 ms a moins de 20 cents)
                    if (std::abs (lf - best->anchor) > 0.017f)
                    {
                        best->anchor = lf; best->present = 0; best->drift = n;
                        // une corde qui compte glisse : slide en cours (pas pendant l'attaque d'un coup de mediator, dont la
                        // hauteur bouge toujours un peu : ce n'est pas un slide)
                        if (q.a >= 0.25f * amax && spa > (int) (0.08f * sr)) arpSlideAge = 0;
                    }
                }
                // confirmation : 25 ms juste apres un coup de mediator, 80 ms sinon (note arrivee par un slide ou un legato :
                // les hauteurs de passage et les partiels qu'un glissement fait apparaitre ne durent jamais autant)
                const int conf = (int) ((pickAge < (int) (0.3f * sr) ? 0.025f : 0.080f) * sr), maxAbs = (int) (0.12f * sr);
                bool newConf = false;
                for (auto& c : arpCand)
                {
                    if (! c.used) continue;
                    if (c.seen) { if (c.drift > 0) c.drift = 0; else { if (c.present < conf && c.present + n >= conf) newConf = true; c.present += n; } c.absent = 0; }
                    else
                    {
                        c.absent += n;
                        if (c.absent > (int) (0.010f * sr) && c.present < conf) c.present = 0;   // presence continue exigee avant confirmation
                        // juste apres un coup de mediator, une note qui ne sonne plus a ete etouffee ou remplacee par la
                        // nouvelle (meme corde) : elle quitte l'arpege tout de suite, l'ancienne note n'est jamais rejouee
                        if (c.absent > maxAbs || (spa < (int) (0.15f * sr) && c.absent > (int) (0.012f * sr))) c.used = false;
                    }
                }
                // une nouvelle note vient de se confirmer : celles qui ne sonnent deja plus ont ete remplacees (legato,
                // meme corde) et quittent l'arpege tout de suite
                if (newConf) for (auto& c : arpCand) if (c.used && ! c.seen && c.absent > (int) (0.012f * sr)) c.used = false;
                // notes recentes (2 s) : leurs harmoniques restent des harmoniques meme quand la fondamentale s'eteint la premiere
                for (auto& g : arpGhost) g.age += n;
                for (int k = 0; k < nArpSet; ++k)
                {
                    ArpGhost* slot = nullptr;
                    for (auto& g : arpGhost) if (std::abs (std::log2 (g.f / arpSet[k])) < 0.03f) { slot = &g; break; }
                    if (! slot) { slot = &arpGhost[0]; for (auto& g : arpGhost) if (g.age > slot->age) slot = &g; }
                    slot->f = arpSet[k]; slot->age = 0;
                }
                arpSlideAge += n;
                // pendant un slide (et 60 ms apres), l'arpege garde les notes d'avant : il ne joue jamais les hauteurs
                // de passage ni les partiels que le glissement fait apparaitre ; les nouvelles notes entrent une fois posees
                const bool sliding = arpSlideAge < (int) (0.06f * sr) && nArpSet > 0;
                // candidats confirmes, du plus fort au plus faible, sans les harmoniques
                ArpCand* order[8]; int no = 0;
                if (! sliding) {
                for (auto& c : arpCand) if (c.used && c.present >= conf) order[no++] = &c;
                std::sort (order, order + no, [] (const ArpCand* x, const ArpCand* y) { return x->a > y->a; });
                nArpSet = 0;
                for (int k = 0; k < no && nArpSet < 6; ++k)
                {
                    // harmonique d'une note plus grave, retenue ou encore en train de se poser (fin de slide) : pas une note
                    bool harm = false;
                    for (auto& lo : arpCand)
                    {
                        if (! lo.used || &lo == order[k] || lo.f >= order[k]->f || lo.a < 0.05f * order[k]->a) continue;
                        const float r = order[k]->f / lo.f, m = std::round (r);
                        if (m >= 2.0f && m <= 32.0f && std::abs (r / m - 1.0f) < 0.02f + 0.0008f * m) harm = true;
                    }
                    // ... ou d'une note jouee il y a moins de 2 s (sa fondamentale s'est eteinte avant ses harmoniques), sauf
                    // une note franche (octave jouee exprès : forte, elle domine)
                    if (order[k]->a < 0.35f * arpAref)
                        for (auto& g : arpGhost)
                        {
                            if (g.age > (int) (2.0f * sr) || g.f >= 0.9f * order[k]->f) continue;
                            const float r = order[k]->f / g.f, m = std::round (r);
                            if (m >= 2.0f && m <= 8.0f && std::abs (r / m - 1.0f) < 0.02f + 0.0008f * m) harm = true;
                        }
                    // ... ou d'une note plus grave qui sonne encore dans le banc (corde voisine laissee sonner)
                    for (int j = 0; j < nn && ! harm; ++j)
                    {
                        const auto& lo = octBank.note (j);
                        if (lo.f >= 0.9f * order[k]->f || lo.a < 0.05f * order[k]->a) continue;
                        const float r = order[k]->f / lo.f, m = std::round (r);
                        if (m >= 2.0f && m <= 32.0f && std::abs (r / m - 1.0f) < 0.02f + 0.0008f * m) harm = true;
                    }
                    if (! harm) arpSet[nArpSet++] = order[k]->f;
                }
                std::sort (arpSet, arpSet + nArpSet);
                }
            }
            arpSeqLen = pad::arpSequence (p.arpPattern, nArpSet, p.arpOct, arpSeq, 64);
        }
        else { nArpSet = 0; arpHadNotes = false; arpSeqLen = 0; for (auto& c : arpCand) c.used = false; }
        arpBpm = p.arpTempo > 0 ? (float) p.arpTempo : (p.hostBpm > 1.0f ? p.hostBpm : 120.0f);
        arpSynced = p.arpTempo == 0 && p.hostPlaying;
        arpSwSec = swSec;
    }
    // niveau de la nappe : suit la force du jeu au moment de la capture (comme le synthe joue en direct), compresse
    float capScale() const
    {
        const float lc = 0.75f * (1.0f - std::exp (-3.5f * capLvl));
        return std::clamp (lc / kCapRef, 0.30f, 1.25f);
    }
    void startHold (const octbank::OctaveEngine::Note* nt, int k, float swSec)
    {
        dbgCapLvl = capLvl;
        float amax = 0.0f; for (int j = 0; j < k; ++j) amax = std::max (amax, nt[j].a);
        float rel[6], pw = 0.0f;
        for (int j = 0; j < k; ++j) { rel[j] = std::clamp (std::sqrt (nt[j].a / std::max (1.0e-9f, amax)), 0.4f, 1.0f); pw += rel[j] * rel[j]; }
        const float norm = 1.0f / std::sqrt (std::max (1.0f, pw));
        const float atk = std::max (0.12f, swSec);
        const auto& t = pad::padTimbre (curEng);
        for (int j = 0; j < k; ++j)
        {
            heldF[j] = nt[j].f;
            holdPad.v[(size_t) j].start (nt[j].f, t, capScale() * kPadCal * t.gain * rel[j] * norm * std::pow (std::min (3.0f, (float) k), 0.25f) / 1.05f, atk, -1, 1.0f, 0.0f, 0.0f, sr, false);
        }
        for (int j = k; j < 6; ++j) holdPad.v[(size_t) j].release (0.3f);
        nHeld = k;
    }
    void startDrone (const octbank::OctaveEngine::Note* nt, int k, float swSec, bool texture)
    {
        if (texture)
        {
            // TEXTURE : chaque note jouee s'empile dans le drone (voir addTex)
            float amax = 0.0f; for (int j = 0; j < k; ++j) amax = std::max (amax, nt[j].a);
            for (int j = 0; j < k; ++j) addTex (nt[j].f, std::clamp (std::sqrt (nt[j].a / std::max (1.0e-9f, amax)), 0.45f, 1.0f), swSec, texDur);
            droneF = nt[0].f;
            return;
        }
        const float f0 = nt[0].f;                                               // la note la plus grave
        droneF = f0;
        const float atk = std::max (0.6f, swSec);
        const float cs = capScale();
        dronePad.v[0].start (f0, pad::droneTimbre(), 0.26f * cs, atk, -1, 1.5f, 0.0f, 0.0f, sr, false);
        if (f0 * 0.5f >= 38.0f) dronePad.v[1].start (f0 * 0.5f, pad::droneTimbre(), 0.22f * cs, atk * 1.3f, -1, 1.5f, 0.0f, 0.0f, sr, false);
        else                     dronePad.v[1].start (f0 * 2.0f, pad::droneTimbre(), 0.12f * cs, atk * 1.3f, -1, 1.5f, 0.0f, 0.0f, sr, false);
    }
    // DRONE TEXTURE : notes empilees. Chaque note jouee pendant que DRONE est allume (texture) entre dans le drone en
    // trois couches (fondamentale epaisse avec sa sous-octave, quinte, octave) qui respirent chacune a leur rythme ; elle
    // s'installe doucement puis s'eteint sur la duree choisie : les notes se superposent et se fondent les unes dans les autres
    struct TexNote { float f = 0.0f, atk = 1.0f, hold = 4.0f, rel = 10.0f; long age = 0; bool on = false, released = false; };
    TexNote texN[8]; float texGain = 1.0f, texDur = 10.0f; std::uint32_t texRng = 0x2468u; int lastPickSeen = 1 << 30; bool texPickPending = false; bool droneTexWas = true;
    float texRnd() { texRng = texRng * 1664525u + 1013904223u; return (float) (texRng >> 8) / 16777216.0f; }
    void addTex (float f, float rel, float swSec, float dur)
    {
        while (f > 1000.0f) f *= 0.5f;
        if (f < 30.0f) return;
        // meme note deja en train de s'installer : rien a faire ; plus ancienne : elle est relancee (nouvelle duree)
        for (int k = 0; k < 8; ++k)
            if (texN[k].on && std::abs (std::log2 (texN[k].f / f)) < 0.035f)
            {
                if (texN[k].age < (long) (1.5f * sr) || rel < 0.75f) return;    // corde qui sonne encore, pas rejouee : on la laisse
                for (int v = 0; v < 3; ++v) droneTex.v[(size_t) (3 * k + v)].release (0.8f);
                texN[k].on = false;
            }
        int slot = -1;
        for (int k = 0; k < 8 && slot < 0; ++k)
        {
            bool idle = ! texN[k].on;
            for (int v = 0; v < 3; ++v) idle = idle && ! droneTex.v[(size_t) (3 * k + v)].active();
            if (idle) slot = k;
        }
        if (slot < 0) { slot = 0; for (int k = 1; k < 8; ++k) if (texN[k].age > texN[slot].age) slot = k; }   // la plus ancienne laisse sa place
        auto& T = texN[slot];
        T.f = f; T.age = 0; T.on = true; T.released = false;
        T.atk = std::max (1.2f, swSec);
        // la note tient puis s'eteint : elle s'entend sur toute la duree choisie (tenue ~55 %, extinction ~45 %)
        T.hold = std::max (0.0f, 0.55f * dur - T.atk);
        T.rel = std::max (0.8f, 0.45f * dur * 1.6f);
        const float cs = capScale();
        const float base = 0.24f * cs * rel;
        const float side = (slot & 1) ? 1.0f : -1.0f;
        const pad::Timbre tr { 3, 9.0f, 0.5f, 0.30f, f < 220.0f ? 0.35f : 0.0f, 3.5f, 3000.0f, 0.7f, false, 0.30f, 1.0f };
        const pad::Timbre t5 { 2, 12.0f, 0.5f, 0.0f, 0.0f, 4.5f, 3500.0f, 0.7f, false, 0.35f, 1.0f };
        const pad::Timbre t8 { 2, 14.0f, 0.5f, 0.20f, 0.0f, 4.0f, 3500.0f, 0.7f, false, 0.35f, 1.0f };
        const float ratio[3] = { 1.0f, 1.5f, 2.0f }, lev[3] = { 1.0f, 0.38f, 0.32f }, amD[3] = { 0.22f, 0.70f, 0.65f };
        const float pan[3] = { 0.12f * side, -0.45f * side, 0.50f * side };
        for (int v = 0; v < 3; ++v)
        {
            auto& vo = droneTex.v[(size_t) (3 * slot + v)];
            vo.start (f * ratio[v], v == 0 ? tr : (v == 1 ? t5 : t8), base * lev[v], T.atk * (1.0f + 0.35f * (float) v), -1, T.rel, 0.0f, 0.0f, sr, false);
            vo.amDepth = amD[v]; vo.amInc = (0.02f + 0.07f * texRnd()) / sr; vo.amPh = texRnd();
            vo.lfoInc = (0.03f + 0.05f * texRnd()) / sr;
            vo.panL = std::sqrt (1.0f - pan[v]); vo.panR = std::sqrt (1.0f + pan[v]);
        }
    }
    void texBlock (int n)
    {
        float w = 0.0f;
        for (int k = 0; k < 8; ++k)
        {
            auto& T = texN[k];
            if (! T.on) continue;
            T.age += n;
            if (! T.released && T.age >= (long) ((T.atk + T.hold) * sr)) { for (int v = 0; v < 3; ++v) droneTex.v[(size_t) (3 * k + v)].release (T.rel); T.released = true; }
            bool any = false; for (int v = 0; v < 3; ++v) any = any || droneTex.v[(size_t) (3 * k + v)].active();
            if (! any && T.released) { T.on = false; continue; }
            const auto& r0 = droneTex.v[(size_t) (3 * k)];
            w += r0.level > 0.0f ? std::min (1.0f, r0.env / r0.level) : 0.0f;    // poids = niveau ou en est la note
        }
        // plus il y a de notes empilees, plus chacune se fait discrete : le niveau du drone reste le meme
        const float g = 1.0f / std::sqrt (std::max (1.0f, 0.7f * w + 0.3f));
        texGain += (1.0f - std::exp (-(float) n / (0.4f * sr))) * (g - texGain);
    }
    void padSample (const Params& p, int i, float& pl, float& pr)
    {
        holdAud += 0.0008f * ((p.arpOn ? 0.0f : 1.0f) - holdAud);
        if (holdPad.active()) { float a = 0.0f, b = 0.0f; holdPad.render (a, b); pl += a * holdAud; pr += b * holdAud; }
        if (dronePad.active()) dronePad.render (pl, pr);
        if (droneTex.active()) { float a = 0.0f, b = 0.0f; droneTex.render (a, b); pl += a * texGain; pr += b * texGain; }
        if (p.arpOn)
        {
            const double beatInc = (double) arpBpm / (60.0 * (double) sr);
            const double stepB = (double) pad::ArpSpec::rateBeats (p.arpRate);
            double pos;
            if (arpSynced) pos = p.hostPpq + (double) i * beatInc;
            else { pos = arpFree; arpFree += beatInc; }
            // swing : un pas sur deux retarde (0 = droit, 100 % = la 2e note d'une paire a 75 % de la paire)
            const double sw = 0.5 * (double) std::clamp (p.arpSwing, 0.0f, 1.0f);
            const double pairLen = 2.0 * stepB;
            const double pair = std::floor (pos / pairLen), r = pos - pair * pairLen;
            long step = (long) pair * 2 + (r >= stepB * (1.0 + sw) ? 1 : 0);
            // la guitare joue-t-elle ? (hysteresis : demarre au-dessus de -50 dB, s'arrete 60 ms sous -58 dB)
            if (holdState == 3) arpPlay = true;
            else if (lvl > 0.0030f) { arpPlay = true; arpQuiet = 0; }
            else if (lvl < 0.0012f) { if (++arpQuiet > (int) (0.06f * sr)) arpPlay = false; }
            else arpQuiet = 0;
            const bool have = nArpSet > 0 && arpSeqLen > 0 && arpPlay;
            ++arpClock;
            const float stepSec = (float) (stepB * 60.0 / (double) arpBpm);
            if (! have)
            {
                // trou court (changement de note : l'ancienne s'arrete, la nouvelle n'est pas encore confirmee) : la grille
                // continue et le pas manque est joue des que la nouvelle note arrive ; long silence : l'arpege repart a zero
                if (arpHadNotes)
                {
                    if (++arpGapN > (int) (0.40f * sr)) { arpHadNotes = false; arpMissed = false; }
                    else if (step != arpLast) { arpMissed = true; arpMissedAt = arpClock; }
                }
            }
            else
            {
                bool trig = false;
                if (! arpHadNotes)
                {
                    trig = true; arpHadNotes = true; arpSeqPos = 0;
                    if (! arpSynced) { arpFree = beatInc; step = 0; }
                }
                else if (step != arpLast) trig = true;
                else if (arpMissed && arpClock - arpMissedAt < (long) (0.5f * stepSec * sr)) trig = true;   // pas manque, joue en retard
                arpMissed = false; arpGapN = 0;
                if (trig && arpClock - arpLastTrig < (long) (0.3f * stepSec * sr)) trig = false;   // jamais deux notes trop rapprochees
                if (trig)
                {
                    const float swingK = (float) ((step & 1) == 0 ? 1.0 + sw : 1.0 - sw);         // pas long / pas court du swing
                    arpFire (p, stepSec, swingK); arpLastTrig = arpClock;
                }
            }
            arpLast = step;
        }
        if (arpSyn.active()) arpSyn.render (pl, pr);
    }
    void arpVoice (const Params& p, float f, float lev, float stepSec, float durSteps, bool accent)
    {
        while (f > 2400.0f) f *= 0.5f;
        while (f < 30.0f) f *= 2.0f;
        const int eng = curEng;
        pad::Timbre t = pad::padTimbre (eng);
        t.uni = std::min (t.uni, 3); t.detCents *= 0.6f; t.cut *= 0.55f;
        static const float fAmtE[6] = { 1.6f, 3.2f, 2.2f, 1.2f, 2.2f, 1.8f };
        const float atk = std::clamp (arpSwSec > 0.0f ? arpSwSec : 0.0015f, 0.0015f, 0.6f * stepSec);
        const long gate = (long) (std::clamp (p.arpGate, 0.05f, 1.0f) * durSteps * stepSec * sr);
        const float rel = std::clamp (0.30f * stepSec, 0.03f, 0.8f);
        const float acc = accent ? 1.45f : 1.0f;                                  // accent : plus fort, filtre plus ouvert
        arpSyn.v[(size_t) arpVoiceRR].start (f, t, std::min (1.2f, lev * t.gain * acc), atk, std::max (1L, gate), rel,
                                             fAmtE[eng] * (accent ? 1.6f : 1.0f), std::clamp (0.35f * stepSec, 0.03f, 0.5f), sr, false);
        arpVoiceRR = (arpVoiceRR + 1) % (int) arpSyn.v.size();
    }
    void arpFire (const Params& p, float stepSec, float swingK)
    {
        const float lev = holdState == 3 ? kArpCal * 0.17f : kArpCal * 0.75f * (1.0f - std::exp (-3.5f * lvl));
        const int pat = std::clamp (p.arpPattern, 0, pad::ArpSpec::numPatterns - 1);
        if (pat == 5)                                                             // CHORD : tout l'accord a chaque pas
        {
            const float g = 1.0f / std::sqrt ((float) std::max (1, nArpSet));
            for (int k = 0; k < nArpSet; ++k) arpVoice (p, arpSet[k], lev * g * 1.3f, stepSec, swingK, false);
            ++arpSeqPos; return;
        }
        if (pat == 6)                                                             // STEPS : pas programmes
        {
            const int len = std::clamp (p.arpLength, 1, pad::kArpSteps);
            const int idx = arpSeqPos % len;
            ++arpSeqPos; arpPlayStep = idx;
            const auto st = pad::ArpStep::unpack (p.arpSteps[idx]);
            if (st.kind != pad::ArpStep::note) return;                            // silence, ou liaison deja jouee par la note d'avant
            int ties = 0;                                                         // liaisons qui suivent : la note dure d'autant de pas
            while (ties < len - 1 && pad::ArpStep::unpack (p.arpSteps[(idx + 1 + ties) % len]).kind == pad::ArpStep::tie) ++ties;
            const float dur = (float) ties + swingK;
            const float octK = std::exp2 ((float) st.oct);
            if (p.arpStepInterval)
                arpVoice (p, arpSet[0] * std::exp2 ((float) st.semi / 12.0f) * octK, lev, stepSec, dur, st.acc);
            else if (st.deg == 7)
            {
                const float g = 1.0f / std::sqrt ((float) std::max (1, nArpSet));
                for (int k = 0; k < nArpSet; ++k) arpVoice (p, arpSet[k] * octK, lev * g * 1.3f, stepSec, dur, st.acc);
            }
            else
            {
                // degre plus haut que le nombre de notes jouees : on repart de la plus grave, une octave au-dessus
                const int d = st.deg - 1;
                arpVoice (p, arpSet[d % nArpSet] * (float) (1 << std::min (2, d / nArpSet)) * octK, lev, stepSec, dur, st.acc);
            }
            return;
        }
        int idx;
        if (pat == 4)
        {
            arpRng = arpRng * 1664525u + 1013904223u;
            idx = (int) ((arpRng >> 8) % (std::uint32_t) arpSeqLen);
            if (arpSeqLen > 1 && idx == arpPrev) idx = (idx + 1) % arpSeqLen;
        }
        else idx = arpSeq[arpSeqPos % arpSeqLen];
        ++arpSeqPos; arpPrev = idx;
        arpVoice (p, arpSet[idx % nArpSet] * (float) (1 << std::min (2, idx / nArpSet)), lev, stepSec, swingK, false);
    }
public:
    std::atomic<int> arpPlayStep { -1 };                                          // pas en cours (motif STEPS), pour l'editeur
private:

    pad::PadGroup<6> holdPad; pad::PadGroup<2> dronePad; pad::PadGroup<24> droneTex; pad::PadGroup<8> arpSyn; pad::Bloom bloom;
    int holdState = 0, droneState = 0, capTarget = 0, capLeft = 0, nHeld = 0; long bankRunN = 0; bool holdWas = false, droneWas = false;
    float heldF[6] {}, droneF = 0.0f, swPh = 1.0f, swInc = 0.0f, liveDuck = 0.0f, duckT = 0.0f, duckC = 0.001f, holdAud = 1.0f, bloomX = 0.0f;
    struct ArpCand { float f = 0.0f, a = 0.0f, anchor = 0.0f; int present = 0, absent = 0, drift = 0; bool used = false, seen = false; };
    std::array<ArpCand, 8> arpCand {};
    float arpSet[6] {}; int arpAge[6] {}; bool arpPlay = false; float arpAref = 0.0f; int arpSlideAge = 1 << 20; int arpQuiet = 0; struct ArpGhost { float f = 1.0f; int age = 1 << 28; }; ArpGhost arpGhost[8]; long arpLastTrig = -1000000, arpMissedAt = 0; int arpGapN = 0; bool arpMissed = false; int nArpSet = 0, arpSeq[64] {}, arpSeqLen = 0, arpSeqPos = 0, arpPrev = -1, arpVoiceRR = 0;
    long arpLast = -1, arpClock = 0; double arpFree = 0.0; bool arpHadNotes = false, arpSynced = false; float arpBpm = 120.0f, arpSwSec = 0.0f; std::uint32_t arpRng = 1u;

    // ------------------------------------------------------------------ moteurs : enveloppes
    struct EngineSpec { float attack, release, filterDecay; };
    static const EngineSpec& spec (int e)
    {
        static const EngineSpec s[5] = {
            { 0.005f, 0.040f, 0.090f },   // DEEP : franc, basse qui claque (attaque plus courte qu'en 1.0 : moins de bavure)
            { 0.004f, 0.060f, 0.220f },   // VINTAGE : filtre qui se referme sur chaque note (« wow » analogique)
            { 0.003f, 0.050f, 0.140f },   // SOLO : lead immediat
            { 0.160f, 0.300f, 0.600f },   // STRINGS : nappe lente
            { 0.004f, 0.050f, 0.150f },   // HARMONY
        };
        return s[std::clamp (e, 0, 4)];
    }

    // ------------------------------------------------------------------ voix : 5 timbres bien distincts
    struct Voice
    {
        std::array<Osc, 15> osc;          // 5 oscillateurs x (centre, bas, haut)
        Svf lp[3], hp[3]; Ladder lad[3];
        float lfo1 = 0, lfo2 = 0; unsigned tick[3] {}; bool copiesLive = false; float satX1[3] {};
        std::uint32_t rng = 1u; float driftV = 0, drift = 0, driftC = 0.00004f;
        // tanh anti-repliement (ADAA du 1er ordre : moyenne exacte de tanh entre deux echantillons, via log cosh)
        static float logCosh (float x) { const float a = std::abs (x); return a + std::log1p (std::exp (-2.0f * a)) - 0.69314718f; }
        static float adaaTanh (float x, float& x1)
        {
            const float d = x - x1; float y;
            if (std::abs (d) < 1.0e-4f) y = std::tanh (0.5f * (x + x1));
            else y = (logCosh (x) - logCosh (x1)) / d;
            x1 = x; return y;
        }
        void clearFilters() { for (int c = 0; c < 3; ++c) { lp[c].reset(); hp[c].reset(); lad[c].reset(); tick[c] = 0; } }
        void reset (float r)
        {
            for (size_t k = 0; k < osc.size(); ++k) osc[k].ph = std::fmod (r * (float) (k + 1) * 0.618f, 1.0f);
            rng = 1u + (std::uint32_t) (r * 4.0e9f); driftV = drift = 0;
            for (int c = 0; c < 3; ++c) { lp[c].reset(); hp[c].reset(); lad[c].reset(); }
        }
        void render (int eng, float f, float det, bool copies, float sr, float env, float fEnv, float& c, float& lo, float& hi)
        {
            lfo1 += 0.83f / sr; if (lfo1 >= 1) lfo1 -= 1;
            lfo2 += 5.3f / sr;  if (lfo2 >= 1) lfo2 -= 1;
            if (! copies) copiesLive = false;
            else if (! copiesLive || det < 1.00002f)
            {
                // copies de modulation calees sur la voix centrale : DEPTH a 0 = son identique, aucun saut de niveau
                for (int k = 0; k < 5; ++k) osc[(size_t) (5 + k)].ph = osc[(size_t) (10 + k)].ph = osc[(size_t) k].ph;
                lp[1] = lp[2] = lp[0]; hp[1] = hp[2] = hp[0]; lad[1] = lad[2] = lad[0];
                copiesLive = true;
            }
            // derive analogique : chaque voix bouge de +/-2 cents tres lentement (bruit filtre ~0,3 Hz) ; jamais deux
            // notes rigoureusement identiques, comme un VCO chauffe
            rng = rng * 1664525u + 1013904223u;
            const float nz = ((float) (rng >> 8) / 8388608.0f - 1.0f) * 120.0f;
            driftV += driftC * (nz - driftV); drift += driftC * (driftV * 3.0f - drift);
            f *= 1.0f + 0.0023f * drift;                                    // ecart-type ~2 cents
            c = one (eng, 0, f, sr, env, fEnv);
            if (copies) { lo = one (eng, 1, f / det, sr, env, fEnv); hi = one (eng, 2, f * det, sr, env, fEnv); }
            else lo = hi = c;
        }
        float one (int eng, int copy, float f, float sr, float env, float fEnv)
        {
            const int b = copy * 5;
            const bool upd = (tick[copy]++ & 1u) == 0u;                       // filtres : coefficients mis a jour un echantillon sur deux
            const float dt = std::min (0.45f, f / sr);
            const float bright = std::min (1.0f, env * 5.0f);                // jeu plus fort = plus brillant
            float s0, q0, s1, q1, s2, q2, s3, q3;
            switch (eng)
            {
                default:
                case 0:   // DEEP : carre 48 % + sinus de renfort (mesure sur l'extrait de Soklo), petit claquement de filtre
                {
                    osc[(size_t) b].tick (dt, 0.48f, s0, q0);
                    const float sine = std::sin (osc[(size_t) b].ph * kTwoPi);
                    if (upd) lp[copy].set (std::min (4200.0f, f * 26.0f * (1.0f + 0.9f * fEnv) * (0.75f + 0.35f * bright)), 0.62f, sr);
                    return lp[copy].lp (0.80f * q0 + 0.36f * sine) * 0.45f;
                }
                case 1:   // VINTAGE : deux scies (+/-6 cents) + sous-octave carree, passe-bas 4 poles qui se referme sur chaque note
                {
                    osc[(size_t) b].tick (dt * 1.00347f, 0.5f, s0, q0);
                    osc[(size_t) b + 1].tick (dt * 0.99654f, 0.5f, s1, q1);
                    osc[(size_t) b + 2].tick (dt * 0.5f, 0.5f, s2, q2);
                    const float cut = f * (1.4f + 16.0f * fEnv + 5.0f * bright);
                    if (upd) lad[copy].set (std::min (cut, 12000.0f), 0.40f, sr);
                    return lad[copy].run ((0.55f * s0 + 0.38f * s1 + 0.30f * q2) * 0.55f) * 1.8f / 0.62f;   // entree moins poussee : chaleur sans repliement
                }
                case 2:   // SOLO : impulsion a largeur modulee + scie, passe-bas resonant et saturation : lead qui tranche
                {
                    const float pw = 0.5f + 0.17f * std::sin (lfo1 * kTwoPi);
                    osc[(size_t) b].tick (dt, pw, s0, q0);
                    osc[(size_t) b + 1].tick (dt * 1.0029f, 0.5f, s1, q1);
                    if (upd) lp[copy].set (std::clamp (f * 11.0f * (1.0f + 0.9f * fEnv) * (0.7f + 0.6f * bright), 500.0f, 9500.0f), 2.2f, sr);
                    return adaaTanh (2.2f * lp[copy].lp (0.55f * q0 + 0.45f * s1), satX1[copy]) * 0.52f;
                }
                case 3:   // STRINGS : ensemble de trois scies a desaccord anime + octave, aere (passe-haut) et doux
                {
                    const float wob = 0.0035f * std::sin (lfo1 * kTwoPi) + 0.0012f * std::sin (lfo2 * kTwoPi);
                    osc[(size_t) b].tick (dt * (0.9940f + wob), 0.5f, s0, q0);
                    osc[(size_t) b + 1].tick (dt * (1.0f - wob * 0.7f), 0.5f, s1, q1);
                    osc[(size_t) b + 2].tick (dt * (1.0062f + wob * 0.5f), 0.5f, s2, q2);
                    osc[(size_t) b + 3].tick (std::min (0.45f, dt * 2.0f), 0.5f, s3, q3);
                    if (upd) { hp[copy].set (f * 0.9f, 0.7f, sr); lp[copy].set (std::min (7000.0f, f * 10.0f), 0.55f, sr); }
                    return lp[copy].lp (hp[copy].hp (0.36f * (s0 + s1 + s2) + 0.16f * s3)) * 1.4f;
                }
                case 4:   // HARMONY : scie + carre, passe-bas moyen (chaque intervalle est une voix de ce type)
                {
                    osc[(size_t) b].tick (dt, 0.5f, s0, q0);
                    if (upd) lp[copy].set (std::min (6500.0f, f * 13.0f * (1.0f + 0.5f * fEnv) * (0.8f + 0.3f * bright)), 0.75f, sr);
                    return lp[copy].lp (0.5f * q0 + 0.5f * s0) * 1.2f;
                }
            }
        }
    };

    // ------------------------------------------------------------------ distorsion (meme gain et mode avant / apres)
    // suréchantillonnage x4 : passe-bas Butterworth d'ordre 8 avant et apres la courbe (repliement repousse sous -60 dB)
    static float curve (float x, float d, int mode)
    {
        switch (mode)
        {
            default:
            case 0: { const float v = d * x * 1.2f; return std::tanh (v + 0.18f) - 0.17808f; }                // SOFT : arrondi, legerement asymetrique (lampe)
            case 1: { const float v = d * x * 2.0f; const float k = v > 0.0f ? 1.0f : 0.82f; const float u = v / k, a = u * u;   // HARD : diodes franches, seuils
                      return k * u / std::sqrt (std::cbrt (1.0f + a * a * a)); }                                                // un peu differents (+/-)
            case 2: { const float v = d * x * 1.3f; return std::tanh (v + 0.32f * v * v); }                  // RICH : harmoniques paires
            case 3: { const float v = d * x * 1.6f; return std::sin (v * 1.5708f); }                          // WAVEFOLD : repli sur soi
        }
    }
    // reglage des filtres d'avant et d'apres saturation (une fois par bloc) : comme dans les bonnes pedales, on
    // resserre le grave et on pousse les mediums AVANT d'ecreter (pas de bouillie, attaque nette), puis on arrondit
    // l'aigu APRES (plus de grésillement), d'autant plus que le gain monte
    void setDistTone (int mode, float g)
    {
        if (mode == distToneMode && std::abs (g - distToneG) < 0.002f) return;
        distToneMode = mode; distToneG = g;
        struct T { float hp, midHz, midQ, midDb, lp0, lp1, lpQ; };
        static const T t[4] = {
            { 110.0f, 720.0f, 0.8f, 5.0f, 7200.0f, 4800.0f, 0.65f },   // SOFT  : facon Tube Screamer / lampe (bosse a 720 Hz)
            {  70.0f, 1000.0f, 0.7f, 3.0f, 6500.0f, 3800.0f, 0.70f },  // HARD  : facon RAT (diodes franches, filtre de tonalite)
            {  45.0f, 450.0f, 0.6f, 2.0f, 8000.0f, 5200.0f, 0.60f },   // RICH  : facon fuzz / ampli pousse (graves pleins)
            {  60.0f, 900.0f, 0.7f, 0.0f, 9000.0f, 7000.0f, 0.55f },   // FOLD  : repli : on garde l'aigu
        };
        const T& a = t[std::clamp (mode, 0, 3)];
        for (int st = 0; st < 4; ++st)
        {
            dPreHp[st].hp (a.hp, 0.6f, sr); dPreMid[st].peak (a.midHz, a.midQ, a.midDb, sr);
            const float lpHz = a.lp0 + (a.lp1 - a.lp0) * g;
            dPostLp[st].lp (lpHz, a.lpQ, sr); dPostLp2[st].lp (lpHz * 1.35f, 0.5f, sr);
        }
    }
    float shape (float x, float d, float comp, int mode, int st)
    {
        auto& up = osUp[st]; auto& dn = osDn[st];
        x = dPreMid[st].run (dPreHp[st].run (x));
        float y = 0.0f;
        for (int k = 0; k < kOs; ++k)
        {
            float u = (k == 0 ? x * (float) kOs : 0.0f);
            for (auto& f : up) u = f.lp (u);
            float v;
            if (mode == 3)
            {
                // WAVEFOLD : repli anti-repliement (ADAA : moyenne exacte de sin entre deux echantillons, primitive -cos/k)
                const float kk = std::pow (d, 0.55f) * 1.6f * 1.5708f, du = u - foldX1[st];   // gain du repli plafonne (~20 dB) : au-dela, ce n est plus que du bruit
                v = std::abs (du) * kk < 1.0e-3f ? std::sin (kk * 0.5f * (u + foldX1[st]))
                                                 : (std::cos (kk * foldX1[st]) - std::cos (kk * u)) / (kk * du);
                foldX1[st] = u;
                v *= 1.4f;                                                      // meme niveau percu que les autres modes
            }
            else v = curve (u, d, mode);
            for (auto& f : dn) v = f.lp (v);
            if (k == 0) y = v;                                                  // on garde un echantillon sur 4
        }
        y = dcPre[st].run (y);
        return dPostLp2[st].run (dPostLp[st].run (y)) * comp;
    }
    static constexpr int kOs = 4;
    void prepareOversampling()
    {
        static const float q[4] = { 0.5098f, 0.6013f, 0.9000f, 2.5629f };   // Butterworth ordre 8
        // filtre de decimation sous 16 kHz : les harmoniques entre 20 et 28 kHz (Rich, Wavefold) ne se replient plus dans l'aigu
        const float fcUp = std::min (19000.0f, 0.40f * sr), fcDn = std::min (15500.0f, 0.33f * sr);
        for (int st = 0; st < 4; ++st)
            for (int i = 0; i < 4; ++i)
            {
                osUp[st][i].set (fcUp, q[i], sr * kOs); osUp[st][i].reset();
                osDn[st][i].set (fcDn, q[i], sr * kOs); osDn[st][i].reset();
            }
        for (auto& l : lpPre) l.setHz (11000.0f, sr);
        for (int st = 0; st < 4; ++st) { dPreHp[st].reset(); dPreMid[st].reset(); dPostLp[st].reset(); dPostLp2[st].reset(); }
        distToneMode = -1;
        chorus.prepare (sr); ensemble.prepare (sr);
    }
    Svf osUp[4][4], osDn[4][4]; float foldX1[4] {};
    Biquad dPreHp[4], dPreMid[4], dPostLp[4], dPostLp2[4]; int distToneMode = -1; float distToneG = -1.0f;

    // ------------------------------------------------------------------ bitcrush : frequence plafonnee a 44,1 kHz, resolution 1-24 bits
    void crush (float& l, float& r, float hz, float bits)
    {
        // CRUSH a 0 % (44,1 kHz) : aucun echantillonnage-blocage, le son passe intact (avant : blocage a 44,1 kHz dans un
        // projet a 48 kHz = bruit de repliement a -28 dB meme reglage a zero)
        if (hz < 43000.0f)
        {
            crushPh += std::min (1.0f, hz / sr);
            if (crushPh >= 1.0f) { crushPh -= 1.0f; crushHold[0] = l; crushHold[1] = r; }
            l = crushHold[0]; r = crushHold[1];
        }
        else { crushHold[0] = l; crushHold[1] = r; crushPh = 0.0f; }
        if (bits < 23.9f)
        {
            const float q = std::exp2 (bits - 1.0f);
            l = std::round (l * q) / q; r = std::round (r * q) / q;
        }
    }

    // ------------------------------------------------------------------ reverb a porte (non lineaire) :
    // multi-prises a amplitude constante sur toute la duree puis coupure franche (rampe de 6 %),
    // diffusion par passe-tout differents a gauche et a droite, prises legerement modulees, filtres.
    struct Allpass
    {
        std::vector<float> b; int i = 0; float g = 0.62f;
        void prepare (int n) { b.assign ((size_t) std::max (1, n), 0.0f); i = 0; }
        float run (float x) { const float d = b[(size_t) i]; const float y = -g * x + d; b[(size_t) i] = x + g * y; if (++i >= (int) b.size()) i = 0; return y; }
    };
    static constexpr int kTaps = 56;
    void verb (float l, float r, float ms, float& wl, float& wr)
    {
        const int size = (int) verbBuf[0].size();
        float in[2] = { l, r };
        for (int c = 0; c < 2; ++c)
        {
            float v = in[c];
            for (auto& a : ap[c]) v = a.run (v);
            verbBuf[c][(size_t) verbW] = v;
        }
        const float g = 1.55f / std::sqrt ((float) kTaps);
        float out[2] = { 0, 0 };
        lfoPh += 0.45f / sr; if (lfoPh >= 1.0f) lfoPh -= 1.0f;
        if (tapTick-- <= 0)
        {
            tapTick = 15;
            const float T = (0.030f + 0.97f * ms * 0.001f) * sr;
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < kTaps; ++k)
                {
                    const float wob = 0.00045f * sr * std::sin (kTwoPi * (lfoPh + tapLfoPh[c][k]));
                    tapDly[c][k] = std::max (1.0f, tapPos[c][k] * T + wob);
                    const float pos = tapPos[c][k];
                    tapGain[c][k] = (pos > 0.94f ? (1.0f - pos) / 0.06f : 1.0f) * (pos < 0.05f ? 0.55f + 9.0f * pos : 1.0f) * (k & 1 ? -1.0f : 1.0f);
                }
        }
        for (int c = 0; c < 2; ++c)
        {
            float s = 0.0f;
            for (int k = 0; k < kTaps; ++k)
            {
                float fpos = (float) verbW - tapDly[c][k];
                if (fpos < 0.0f) fpos += (float) size;
                int i0 = (int) fpos; const float fr = fpos - (float) i0;
                if (i0 >= size) i0 -= size;
                const int i1 = i0 + 1 < size ? i0 + 1 : 0;
                const float* vb = verbBuf[c].data();
                const float smp = vb[i0] + fr * (vb[i1] - vb[i0]);
                s += smp * tapGain[c][k];                                   // montee rapide, plein, coupure franche
            }
            out[c] = vLp[c].lp (vHp[c].hp (s * g));
        }
        verbW = (verbW + 1) % size;
        wl = out[0]; wr = out[1];
    }

public:
    // FREQ en mode TRACK : rapport musical (sommes et differences harmoniques) choisi par la position du potard
    static float ringRatio (float hz)
    {
        static const float r[10] = { 0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f };
        const float t = std::clamp (std::log (std::max (20.0f, hz) / 20.0f) / std::log (250.0f), 0.0f, 1.0f);   // 20 Hz - 5 kHz
        return r[std::clamp ((int) std::lround (t * 9.0f), 0, 9)];
    }
private:
    // ------------------------------------------------------------------ lissage
    struct Smooth
    {
        float v = 0, t = 0, c = 0.999f;
        void reset (float sr, float sec, float init) { v = t = init; c = std::exp (-1.0f / (sec * sr)); }
        void target (float x) { t = x; }
        float next() { v = t + (v - t) * c; if (std::abs (v - t) < 1.0e-6f) v = t; return v; }   // atteint exactement la cible (bypass exact)
    };
    struct OnFade { float v = 0; void set (bool on) { want = on ? 1.0f : 0.0f; } float next() { v += (want - v) * 0.004f; if (std::abs (v - want) < 1e-4f) v = want; return v; } float want = 0; };

    static double rand01() { static std::uint32_t s = 12345u; s = s * 1664525u + 1013904223u; return (double) (s >> 8) / 16777216.0; }    // ------------------------------------------------------------------ etat
    float sr = 48000.0f;
    PitchTracker tracker;
    std::array<Voice, 3> voices;
    Svf inHp, onHp;
    float hfFast = 0, hfSlow = 0;
    static constexpr int kHfRing = 57;                                      // 57 x 0,7 ms = 40 ms
    std::array<float, kHfRing> hfRing {}, lfRing {}; int hfPos = 0, hfTick = 0; float lfFast = 0, lfSlow = 0;
    float envFast = 0, envSlow = 0, amp = 0, fEnv = 0, logF = 7, logFTarget = 7, candLog = 0;
    bool haveNote = false, gateOn = false;
    float lvlPeak = 0.0f, lvl = 0.0f;
    DcBlock synDc[2];
    int holdN = 0, waitN = 0, onsetN = 0, candVotes = 0;
    bool dOnSeen = false; Chorus chorus, ensemble; float chorusDepthS = 0.0f;
    int armN = 9600, pickWarm = 0;
    Svf polyLp[2]; float polyPk = 0.0f, polyLv = 0.0f, polyAtkC = 0.9f, polyRelC = 0.999f, polySmC = 0.01f, ringNoteHz = 110.0f;
    static constexpr float kPolyCal = 3.2f; int polyFillN = 1200;
    OnePole dvLp[2], dvCol[2]; float dvEnv = 0.0f, dvRelC = 0.999f; int dvColEng = -1;
    bool strongPick = false; int pickAge = 1 << 20, fillMaxN = 1440, pickConfirmN = 192; float pickRef = 0.0f;
    float slope = 0.0f, lead = 0.0f, slopeC = 0.001f, leadC = 0.001f, modLfo = 0.0f, noteMax = 0.0f, fillAmt = 0.0f, fillUpC = 0.5f, fillDnC = 0.005f;

    Smooth sMix, sSynMix, sIn, sOut, sDist, sModD, sModM, sRingHz, sRingM, sCrHz, sBits, sVerbMs, sVerbM, sActive;
    std::array<Smooth, 2> modOnG;
    std::array<Smooth, 3> voiceGain;
public: octbank::OctaveEngine octBank; std::vector<float> octBuf; std::array<std::vector<float>, 4> octOut; bool octRun = false;
    float ng = 1.0f, ngEnv = 0.0f, ngDb = 0.0f, ngThr = -60.0f, ngThrT = -60.0f; bool ngOpen = true, ngOff = false; int ngHold = 0; OnePole ngHp1, ngHp2;
    private: Smooth octG, sOct2, sOct1, sOctU;
    OnFade onG[4];
    DcBlock dcPre[4]; OnePole lpPre[4];
    float crushPh = 0, crushHold[2] {}, ringPh = 0;
    std::vector<float> verbBuf[2];
    Allpass ap[2][4];
    static constexpr float apMs[2][4] = { { 4.7f, 7.3f, 11.9f, 17.3f }, { 5.3f, 8.9f, 13.1f, 19.7f } };
    float tapPos[2][kTaps] {}, tapLfoPh[2][kTaps] {}, lfoPh = 0;
    float tapDly[2][kTaps] {}, tapGain[2][kTaps] {}; int tapTick = 0;
    void clearVerb()
    {
        for (auto& b : verbBuf) std::fill (b.begin(), b.end(), 0.0f);
        bloom.clear();
        for (auto& c : ap) for (auto& a : c) std::fill (a.b.begin(), a.b.end(), 0.0f);
        vHp[0].reset(); vHp[1].reset(); vLp[0].reset(); vLp[1].reset();
    }
    Svf vHp[2], vLp[2];
    int verbW = 0;
};

} // namespace synthetika
