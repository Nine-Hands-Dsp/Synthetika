// =============================================================================
//  Synthetika (NINE HANDS | DSP) - octaver polyphonique (meme famille d'algorithmes que l'EHX POG,
//  moteur repris de FOG Z) :
//   * la guitare est decoupee par un banc de filtres complexes etroits (5 a 12 Hz de large dans le grave,
//     ~2 bandes par demi-ton au-dessus de 170 Hz) ;
//   * chaque bande donne un signal analytique z = a.e^(i.phi) : -1 oct = a.cos(phi/2), -2 oct = a.cos(phi/4),
//     +1 oct = a.cos(2.phi) ;
//   * seules les bandes qui sont un pic du spectre parlent : chaque partiel de chaque corde donne un seul
//     partiel transpose -> accords, arpeges, slides et notes tres graves sans aucune detection de hauteur,
//     donc sans delai d'identification ni fausse octave.
//  Adaptation Synthetika : bandes de 24 Hz a 2,6 kHz (cordes de Si grave des 7 et 8 cordes), calculees a 6 kHz
//  sous 500 Hz et a 12 kHz au-dessus (CPU divise par 4), traitement par blocs de taille quelconque.
// =============================================================================
#pragma once
#include <vector>
#include <cmath>
#include <algorithm>

namespace synthetika { namespace octbank {
constexpr int kVoices = 4;   // -2, -1, +1, synthe polyphonique (moteur POLY) a la place du +2 de FOG Z
struct BankConfig
{
    float q = 30.0f, bmin = 12.0f, spacing = 0.6f;   // band = max(bmin, f/q) ; step = spacing * band
    int   stages = 3;
};
inline BankConfig& bankConfig() { static BankConfig c; return c; }

class OctaveBank
{
public:
    static float bandwidth (float f) { return std::max (bankConfig().bmin, f / bankConfig().q); }   // combined -3 dB bandwidth
    static std::vector<float> allCentres()
    {
        std::vector<float> c; float f = 24.0f;
        while (f < 2600.0f) { c.push_back (f); f += bankConfig().spacing * bandwidth (f); }
        return c;
    }
    // owns the bands [fLo, fHi); 3 guard bands each side are computed only to judge peaks
    void prepare (double sampleRate, float fLo = 0.0f, float fHi = 1.0e9f)
    {
        fs = (float) sampleRate;
        centres.clear(); owned.clear();
        const auto all = allCentres();
        int first = -1, last = -1;
        for (int i = 0; i < (int) all.size(); ++i)
            if (all[(size_t) i] >= fLo && all[(size_t) i] < fHi && all[(size_t) i] < 0.40f * fs) { if (first < 0) first = i; last = i; }
        for (int i = std::max (0, first - 3); first >= 0 && i <= std::min ((int) all.size() - 1, last + 3); ++i)
        {
            if (all[(size_t) i] >= 0.42f * fs) break;
            centres.push_back (all[(size_t) i]);
            owned.push_back (i >= first && i <= last ? 1.0f : 0.0f);
        }
        N = (int) centres.size();
        auto rs = [this] (std::vector<float>& v, float val = 0.0f) { v.assign ((size_t) N + 2, val); };
        rs (pr); rs (pi); rs (cg);
        rs (y1r); rs (y1i); rs (y2r); rs (y2i); rs (y3r); rs (y3i);
        stages = bankConfig().stages;
        rs (upr, 1.0f); rs (upi); rs (wr, 1.0f); rs (wi); rs (qr, 1.0f); rs (qi);
        rs (amp); rs (slow); rs (gate); rs (env, 1.0f); rs (retrig);
        rs (spr, 1.0f); rs (spi); rs (avr, 1.0f); rs (avi); rs (fundT); rs (fundG); rs (nHarm); rs (fundNew); rs (fundCnt); rs (swPh, 1.0f);
        rs (vU1); rs (vU2); rs (vD1); rs (vD2); rs (wUp1); rs (wUp2); rs (onsetHold); rs (nfl, 1.0e-6f);

        for (int k = 0; k < N; ++k)
        {
            const float fc = centres[(size_t) k];
            // -3 dB bandwidth of one stage so that the cascade has bandwidth(fc)
            const float bw = bandwidth (fc) / std::sqrt (std::pow (2.0f, 1.0f / (float) stages) - 1.0f);
            const float r  = std::exp (-juce_pi_f * bw / fs);
            const float w  = 2.0f * juce_pi_f * fc / fs;
            pr[(size_t) k] = r * std::cos (w);
            pi[(size_t) k] = r * std::sin (w);
            cg[(size_t) k] = 1.0f - r;
            // anti-alias: the shifted partial must stay below ~0.42 fs
            wUp1[(size_t) k] = taper (2.0f * fc, 0.36f * fs, 0.44f * fs);
            wUp2[(size_t) k] = taper (4.0f * fc, 0.36f * fs, 0.44f * fs);
            nHarm[(size_t) k] = (float) std::clamp ((int) (0.42f * fs / fc), 1, 40);   // harmoniques de la scie sous ~0,42 fs
        }
        avC = 1.0f - std::exp (-1.0f / (0.004f * fs));
        fundUp = 1.0f - std::exp (-1.0f / (0.004f * fs));
        fundDown = 1.0f - std::exp (-1.0f / (0.030f * fs));
        gateUp   = 1.0f - std::exp (-1.0f / (0.004f * fs));
        gateDown = 1.0f - std::exp (-1.0f / (0.006f * fs));
        slowCoef = 1.0f - std::exp (-1.0f / (0.060f * fs));
        duckStep = 1.0f / (0.003f * fs);
        nfFall   = 1.0f - std::exp (-1.0f / (0.030f * fs));
        nfRise   = std::pow (10.0f, 1.5f / 20.0f / fs);      // the noise floor estimate climbs 1.5 dB/s at most (long EBow notes stay)
        reset();
    }

    void reset()
    {
        for (int k = 0; k < N + 2; ++k)
        {
            const size_t i = (size_t) k;
            y1r[i] = y1i[i] = y2r[i] = y2i[i] = y3r[i] = y3i[i] = 0.0f;
            upr[i] = 1.0f; upi[i] = 0.0f; wr[i] = 1.0f; wi[i] = 0.0f; qr[i] = 1.0f; qi[i] = 0.0f;
            amp[i] = slow[i] = gate[i] = 0.0f; env[i] = 1.0f; retrig[i] = 0.0f; onsetHold[i] = 0.0f; nfl[i] = 1.0e-6f;
            spr[i] = 1.0f; spi[i] = 0.0f; avr[i] = 1.0f; avi[i] = 0.0f; fundT[i] = fundG[i] = 0.0f; fundCnt[i] = 0.0f; swPh[i] = 1.0f;
        }
    }

    // attackSeconds <= 0  ->  no swell
    void process (const float* in, int numSamples, float attackSeconds,
                  float* outM2, float* outM1, float* outP1, float* outP2)
    {
        const bool  useAttack = attackSeconds > 0.0005f;
        const float attStep   = useAttack ? 1.0f / (attackSeconds * fs) : 1.0f;
        const float floorAmp  = 1.0e-4f;     // ~ -80 dBFS band level: below = silence
        const int   holdLen   = (int) (0.08f * fs);

        for (int n = 0; n < numSamples; ++n)
        {
            const float x = in[n];

            // ---- 1. filter bank + phase work (independent per band -> vectorisable) ----
            for (int k = 0; k < N; ++k)
            {
                const size_t i = (size_t) k;
                const float p_r = pr[i], p_i = pi[i], c = cg[i];
                const float a1r = c * x + p_r * y1r[i] - p_i * y1i[i];
                const float a1i =         p_r * y1i[i] + p_i * y1r[i];
                y1r[i] = a1r; y1i[i] = a1i;
                const float a2r = c * a1r + p_r * y2r[i] - p_i * y2i[i];
                const float a2i = c * a1i + p_r * y2i[i] + p_i * y2r[i];
                y2r[i] = a2r; y2i[i] = a2i;
                float zr = a2r, zi = a2i;
                if (stages > 2)
                {
                    zr = c * a2r + p_r * y3r[i] - p_i * y3i[i];
                    zi = c * a2i + p_r * y3i[i] + p_i * y3r[i];
                    y3r[i] = zr; y3i[i] = zi;
                }

                const float mag = std::sqrt (zr * zr + zi * zi) + 1.0e-20f;
                const float ur = zr / mag, ui = zi / mag;
                amp[i] = mag;

                // rotation since last sample  d = u . conj(u_prev)
                const float dr = ur * upr[i] + ui * upi[i];
                const float di = ui * upr[i] - ur * upi[i];
                upr[i] = ur; upi[i] = ui;
                // moteur POLY : phase propre de la bande (tourne avec le partiel, recalable sur la voisine) et
                // rotation moyenne (frequence instantanee du partiel, lue par le classement des fondamentales)
                {
                    // l'oscillateur avance a la rotation MOYENNE (4 ms) et non instantanee : quand deux cordes ont des
                    // partiels proches dans la meme bande, la phase brute bat ; multipliee par le rang de chaque
                    // harmonique de la scie, ce battement devenait un souffle. Bends et vibrato restent suivis.
                    avr[i] += avC * (dr - avr[i]); avi[i] += avC * (di - avi[i]);
                    const float an = 1.0f / std::sqrt (avr[i] * avr[i] + avi[i] * avi[i] + 1.0e-20f);
                    const float rr = avr[i] * an, ri = avi[i] * an;
                    const float nsr = spr[i] * rr - spi[i] * ri, nsi = spr[i] * ri + spi[i] * rr;
                    const float gs = 1.5f - 0.5f * (nsr * nsr + nsi * nsi);
                    spr[i] = nsr * gs; spi[i] = nsi * gs;
                }

                // half rotation  h = sqrt(d)  (d is close to 1 -> principal root is the right one)
                float hr = 1.0f + dr, hi = di;
                float hn = hr * hr + hi * hi;
                if (hn < 1.0e-12f) { hr = 0.0f; hi = 1.0f; hn = 1.0f; }
                hn = 1.0f / std::sqrt (hn); hr *= hn; hi *= hn;
                // quarter rotation
                float qrr = 1.0f + hr, qri = hi;
                float qn = 1.0f / std::sqrt (qrr * qrr + qri * qri + 1.0e-20f);
                qrr *= qn; qri *= qn;

                // advance the sub-octave phasors and keep them on the unit circle
                float nwr = wr[i] * hr - wi[i] * hi, nwi = wr[i] * hi + wi[i] * hr;
                float g1 = 1.5f - 0.5f * (nwr * nwr + nwi * nwi);
                wr[i] = nwr * g1; wi[i] = nwi * g1;
                float nqr = qr[i] * qrr - qi[i] * qri, nqi = qr[i] * qri + qi[i] * qrr;
                float g2 = 1.5f - 0.5f * (nqr * nqr + nqi * nqi);
                qr[i] = nqr * g2; qi[i] = nqi * g2;

                const float c2 = ur * ur - ui * ui;                          // Re e^(i2phi)
                vU1[i] = c2;
                vD1[i] = wr[i];
                vD2[i] = qr[i];
            }

            // ---- 2. peak picking, gating, per-band attack, summing ----
            float sM2 = 0, sM1 = 0, sP1 = 0, sP2 = 0;
            for (int k = 0; k < N; ++k)
            {
                const size_t i = (size_t) k;
                const float a  = amp[i];
                const float al = k > 0     ? amp[i - 1] : 0.0f;
                const float ar = k < N - 1 ? amp[i + 1] : 0.0f;
                // per-band noise floor (hiss, hum, amp buzz): follows dips fast, rises slowly
                if (a < nfl[i]) nfl[i] += (a - nfl[i]) * nfFall; else nfl[i] *= nfRise;
                // a band may only speak if it is clearly above its own noise (no random 'beeps' in hiss)
                const bool peak = a > al && a >= ar && a > floorAmp && a > (gate[i] > 0.5f ? 2.0f : 4.0f) * nfl[i];   // hysteresis: no chatter

                gate[i] += ((peak ? 1.0f : 0.0f) - gate[i]) * (peak ? gateUp : gateDown);

                // silent bands silently line their sub-octave phasors up with the louder
                // neighbour, so a note that glides from one band to the next stays coherent
                if (gate[i] < 0.001f)
                {
                    const size_t j = (al > ar) ? (k > 0 ? i - 1 : i) : (k < N - 1 ? i + 1 : i);
                    if (j != i)
                    {
                        if (wr[i] * wr[j] + wi[i] * wi[j] < 0.0f) { wr[i] = -wr[i]; wi[i] = -wi[i]; }
                        const float d0 =  qr[i] * qr[j] + qi[i] * qi[j];
                        const float d1 = -qi[i] * qr[j] + qr[i] * qi[j];
                        if (std::abs (d1) > std::abs (d0))
                        {   // rotate by +-90 deg
                            const float tr = qr[i];
                            if (d1 > 0) { qr[i] = -qi[i]; qi[i] = tr; } else { qr[i] = qi[i]; qi[i] = -tr; }
                        }
                        else if (d0 < 0.0f) { qr[i] = -qr[i]; qi[i] = -qi[i]; }
                        vD1[i] = wr[i]; vD2[i] = qr[i];
                        if (fundG[i] < 1.0e-6f) { spr[i] = spr[j]; spi[i] = spi[j]; }   // relais sans saut de phase
                    }
                }

                // per band onset detection -> attack swell
                slow[i] += (a - slow[i]) * slowCoef;
                if (useAttack)
                {
                    if (onsetHold[i] > 0.0f) onsetHold[i] -= 1.0f;
                    else if (a > 1.9f * slow[i] + floorAmp && a > 4.0f * floorAmp)
                    {
                        retrig[i] = 1.0f; onsetHold[i] = (float) holdLen;
                    }
                    if (retrig[i] > 0.0f)
                    {
                        env[i] -= duckStep;
                        if (env[i] <= 0.0f) { env[i] = 0.0f; retrig[i] = 0.0f; }
                    }
                    else env[i] = std::min (1.0f, env[i] + attStep);
                }
                else env[i] = 1.0f;

                // moteur POLY : chaque fondamentale (une par corde qui sonne) donne une scie calee sur la phase de
                // sa corde : polyphonique, sans detection de note, bends et vibrato exacts
                fundG[i] += (fundT[i] - fundG[i]) * (fundT[i] > fundG[i] ? fundUp : fundDown);
                if (fundG[i] > 1.0e-6f)
                {
                    const int nh = (int) nHarm[i];
                    float pr2 = spr[i], pi2 = spi[i], saw = 0.0f;
                    for (int h = 1; h <= nh; ++h)
                    {
                        const float x = juce_pi_f * (float) h / (float) (nh + 1);
                        const float lz = std::sin (x) / x;                    // Lanczos : pas de crepitement de Gibbs
                        saw += pi2 * lz / (float) h;
                        const float t = pr2 * spr[i] - pi2 * spi[i]; pi2 = pr2 * spi[i] + pi2 * spr[i]; pr2 = t;
                    }
                    // SWELL (facon EHX Attack Decay en mode poly) : chaque note qui arrive monte en douceur (cosinus sureleve)
                    float sw = 1.0f;
                    if (swellInc > 0.0f) { swPh[i] = std::min (1.0f, swPh[i] + swellInc); sw = 0.5f - 0.5f * std::cos (juce_pi_f * swPh[i]); }
                    sP2 += fundG[i] * sw * saw * owned[i];
                }

                const float e = env[i];
                const float A = gate[i] * (useAttack ? e * std::sqrt (e) : 1.0f) * a * 2.25f * owned[i];   // swell curve env^1.5: slow start, firm finish
                if (A <= 0.0f) continue;
                sM2 += A * vD2[i];
                sM1 += A * vD1[i];
                sP1 += A * vU1[i] * wUp1[i];
            }
            outM2[n] = sM2; outM1[n] = sM1; outP1[n] = sP1; outP2[n] = sP2;
        }
    }

    int getNumBands() const { return N; }
    // lecture / ecriture pour le classement des fondamentales (moteur POLY)
    int  size() const { return N; }
    bool isPeak (int k) const { return owned[(size_t) k] > 0.5f && gate[(size_t) k] > 0.5f && amp[(size_t) k] > 1.0e-4f; }
    float ampOf (int k) const { return amp[(size_t) k]; }
    float freqOf (int k) const
    {
        const float r = avr[(size_t) k], im = avi[(size_t) k];
        if (r * r + im * im < 0.25f) return centres[(size_t) k];
        return std::abs (std::atan2 (im, r)) * fs / (2.0f * juce_pi_f);
    }
    void setFund (int k, float g) { fundT[(size_t) k] = g; }
    float growthOf (int k) const { return amp[(size_t) k] / (slow[(size_t) k] + 1.0e-6f); }
    bool wasRoot (int k) const
    {
        const size_t i = (size_t) k;
        return fundCnt[i] > 0.0f || (k > 0 && fundCnt[i - 1] > 0.0f) || (k < N - 1 && fundCnt[i + 1] > 0.0f);
    }
    float fundCount (int k) const { return fundCnt[(size_t) k]; }
    void setSwell (float sec) { swellInc = sec > 0.0005f ? 1.0f / (sec * fs) : 0.0f; }
    float centreOf (int k) const { return centres[(size_t) k]; }
    bool ownedBand (int k) const { return owned[(size_t) k] > 0.5f; }
    int nearest (float f) const
    {
        const auto it = std::lower_bound (centres.begin(), centres.end(), f);
        int k = (int) (it - centres.begin());
        if (k >= N) return N - 1;
        if (k > 0 && f - centres[(size_t) k - 1] < centres[(size_t) k] - f) --k;
        return k;
    }
    void beginFund() { std::fill (fundNew.begin(), fundNew.end(), -1.0f); }
    void markFund (int k, float g) { fundNew[(size_t) k] = g; }
    void endFund()
    {
        for (int k = 0; k < N; ++k)
        {
            const size_t i = (size_t) k;
            if (fundNew[i] >= 0.0f)
            {
                // une note qui passe a la bande voisine (bend, slide) garde son anciennete : pas de nouveau delai
                const float prev = std::max (fundCnt[i], std::max (k > 0 ? fundCnt[i - 1] : 0.0f, k < N - 1 ? fundCnt[i + 1] : 0.0f));
                if (fundCnt[i] <= 0.0f)
                {
                    // nouvelle note : la montee (SWELL) repart de zero ; note qui glisse a la bande voisine : elle continue
                    float ph = 0.0f;
                    if (k > 0 && fundCnt[i - 1] > 0.0f) ph = std::max (ph, swPh[i - 1]);
                    if (k < N - 1 && fundCnt[i + 1] > 0.0f) ph = std::max (ph, swPh[i + 1]);
                    swPh[i] = ph;
                }
                else if (swPh[i] > 0.5f && growthOf (k) > 2.2f) swPh[i] = 0.0f;     // meme note rejouee (nouveau coup de mediator)
                fundCnt[i] = std::min (8.0f, (fundCnt[i] > 0.0f ? fundCnt[i] : prev) + 1.0f);
                fundT[i] = fundCnt[i] >= 2.0f ? fundNew[i] : 0.0f;
            }
            else { fundCnt[i] = 0.0f; fundT[i] = 0.0f; }
        }
    }

private:
    static constexpr float juce_pi_f = 3.14159265358979f;
    static float taper (float f, float lo, float hi)
    {
        if (f <= lo) return 1.0f;
        if (f >= hi) return 0.0f;
        return 0.5f + 0.5f * std::cos (juce_pi_f * (f - lo) / (hi - lo));
    }

    float fs = 48000.0f;
    int N = 0;
    std::vector<float> centres, owned;
    std::vector<float> pr, pi, cg, y1r, y1i, y2r, y2i, y3r, y3i, upr, upi, wr, wi, qr, qi;
    int stages = 2;
    std::vector<float> amp, slow, gate, env, retrig, vU1, vU2, vD1, vD2, wUp1, wUp2, onsetHold, nfl;
    std::vector<float> spr, spi, avr, avi, fundT, fundG, nHarm, fundNew, fundCnt, swPh;
    float swellInc = 0.0f;
    float avC = 0.01f, fundUp = 0.01f, fundDown = 0.01f;
    float nfFall = 0.001f, nfRise = 1.0f;
    float gateUp = 0.01f, gateDown = 0.01f, slowCoef = 0.001f, duckStep = 0.01f;
};

// -----------------------------------------------------------------------------
//  One bank running at fs / D, with its own anti-alias decimator / interpolator
// -----------------------------------------------------------------------------
class DecimatedBank
{
public:
    void prepare (double sampleRate, int factor, int maxBlock, float fLo, float fHi)
    {
        D = factor;
        bank.prepare (sampleRate / D, fLo, fHi);
        if (D > 1)
        {
            const int nTaps = 16 * D + 1;
            taps.assign ((size_t) nTaps, 0.0f);
            const double fc = 0.45 / D, PI = 3.14159265358979;
            double sum = 0;
            for (int i = 0; i < nTaps; ++i)
            {
                const double m = i - (nTaps - 1) * 0.5;
                const double sinc = m == 0 ? 2 * fc : std::sin (2 * PI * fc * m) / (PI * m);
                const double win = 0.42 - 0.5 * std::cos (2 * PI * i / (nTaps - 1)) + 0.08 * std::cos (4 * PI * i / (nTaps - 1));
                taps[(size_t) i] = (float) (sinc * win); sum += sinc * win;
            }
            for (auto& t : taps) t = (float) (t / sum);
        }
        hin.assign (taps.size() + 1, 0.0f);
        for (auto& h : hout) h.assign (taps.size() + 1, 0.0f);
        const size_t lo = (size_t) (maxBlock / D + 2);
        lowIn.assign (lo, 0.0f);
        for (auto& v : lowOut) v.assign (lo, 0.0f);
        reset();
    }
    void reset()
    {
        bank.reset(); std::fill (hin.begin(), hin.end(), 0.0f);
        for (auto& h : hout) std::fill (h.begin(), h.end(), 0.0f);
        phase = hp = ophase = ohp = 0;
    }
    int latency() const { return D > 1 ? (int) taps.size() - 1 : 0; }   // in full-rate samples

    // ADDS its four voices into out[0..3]
    void process (const float* in, int n, float attackSec, float* const* out, float* scratch[4])
    {
        if (D == 1)
        {
            bank.process (in, n, attackSec, scratch[0], scratch[1], scratch[2], scratch[3]);
            for (int v = 0; v < kVoices; ++v) for (int i = 0; i < n; ++i) out[v][i] += scratch[v][i];
            return;
        }
        const int T = (int) taps.size();
        int m = 0;
        for (int i = 0; i < n; ++i)
        {
            hin[(size_t) hp] = in[i];
            if (phase == 0)
            {
                float acc = 0; int idx = hp;
                for (int t = 0; t < T; ++t) { acc += taps[(size_t) t] * hin[(size_t) idx]; if (--idx < 0) idx = T - 1; }
                lowIn[(size_t) m++] = acc;
            }
            if (++hp >= T) hp = 0;
            if (++phase >= D) phase = 0;
        }
        bank.process (lowIn.data(), m, attackSec, lowOut[0].data(), lowOut[1].data(), lowOut[2].data(), lowOut[3].data());
        int li = 0;
        for (int i = 0; i < n; ++i)
        {
            const bool fresh = (ophase == 0) && li < m;
            for (int v = 0; v < kVoices; ++v)
            {
                auto& h = hout[(size_t) v];
                h[(size_t) ohp] = fresh ? lowOut[(size_t) v][(size_t) li] * (float) D : 0.0f;
                // only every D-th tap meets a non-zero sample (polyphase)
                float acc = 0;
                int idx = ohp, t = 0;
                // find the first tap that lines up with a stuffed (non-zero) sample
                const int off = ophase;   // samples since last fresh value
                idx = ohp - off; if (idx < 0) idx += T; t = off;
                for (; t < T; t += D) { acc += taps[(size_t) t] * h[(size_t) idx]; idx -= D; if (idx < 0) idx += T; }
                out[v][i] += acc;
            }
            if (ophase == 0 && li < m) ++li;
            if (++ohp >= T) ohp = 0;
            if (++ophase >= D) ophase = 0;
        }
    }
    OctaveBank bank;
private:
    int D = 1, phase = 0, hp = 0, ophase = 0, ohp = 0;
    std::vector<float> taps, hin, lowIn;
    std::vector<float> hout[4], lowOut[4];
};

// -----------------------------------------------------------------------------
//  Two-rate engine: bands under 1 kHz run at ~12 kHz, the others at <= 48 kHz.
//  The faster path is delayed so both arrive together.
// -----------------------------------------------------------------------------
class OctaveEngine
{
public:
    void prepare (double sampleRate, int maxBlock)
    {
        const int dh = std::max (1, (int) std::lround (sampleRate / 12000.0));      // bandes de 500 Hz a 2,6 kHz vers 12 kHz
        const int dl = std::max (1, (int) std::lround (sampleRate / 6000.0));       // bandes graves (< 500 Hz) vers 6 kHz
        constexpr float split = 500.0f;
        low.prepare  (sampleRate, dl, maxBlock, 0.0f, split);
        high.prepare (sampleRate, dh, maxBlock, split, 1.0e9f);
        comp = low.latency() - high.latency();
        for (auto& d : delay) d.assign ((size_t) comp + 1, 0.0f);
        for (auto& s : scratch) s.assign ((size_t) maxBlock + 8, 0.0f);
        for (auto& s : hiOut)   s.assign ((size_t) maxBlock + 8, 0.0f);
        dp = 0;
    }
    void reset() { low.reset(); high.reset(); for (auto& d : delay) std::fill (d.begin(), d.end(), 0.0f); dp = 0; }
    int latency() const { return low.latency(); }

    // out[0..3] = -2, -1, +1, +2   (overwritten)
    void process (const float* in, int n, float attackSec, float* const* out)
    {
        const int cap = std::min (64, (int) scratch[0].size() - 8);         // classement des fondamentales toutes les 64 ech.
        if (n > cap)                                                         // bloc plus grand : en plusieurs fois
        {
            for (int s = 0; s < n; s += cap)
            {
                const int m = std::min (cap, n - s);
                float* o[4] = { out[0] + s, out[1] + s, out[2] + s, out[3] + s };
                process (in + s, m, attackSec, o);
            }
            return;
        }
        if (polyOn) classify(); else if (polyWas) clearFund();
        polyWas = polyOn;
        float* sc[4] = { scratch[0].data(), scratch[1].data(), scratch[2].data(), scratch[3].data() };
        float* ho[4] = { hiOut[0].data(), hiOut[1].data(), hiOut[2].data(), hiOut[3].data() };
        for (int v = 0; v < kVoices; ++v) { std::fill (out[v], out[v] + n, 0.0f); std::fill (ho[v], ho[v] + n, 0.0f); }
        low.process (in, n, attackSec, out, sc);
        high.process (in, n, attackSec, ho, sc);
        const int L = comp + 1;
        for (int i = 0; i < n; ++i)
        {
            for (int v = 0; v < kVoices; ++v)
            {
                auto& d = delay[(size_t) v];
                d[(size_t) dp] = ho[v][i];
                const int rp = (dp + 1) % L;            // oldest sample = comp samples ago
                out[v][i] += comp > 0 ? d[(size_t) rp] : ho[v][i];
            }
            if (++dp >= L) dp = 0;
        }
    }
    bool polyOn = false;
    void setSwell (float sec) { low.bank.setSwell (sec); high.bank.setSwell (sec); }

    // notes qui sonnent (fondamentales confirmees), triees du grave vers l'aigu : frequence (Hz) et energie
    struct Note { float f, a; };
    int numNotes() const { return (int) snap.size(); }
    const Note& note (int i) const { return snap[(size_t) i]; }
    float maxNoteA() const { float m = 0.0f; for (auto& n : snap) m = std::max (m, n.a); return m; }

    // capture d'un accord (HOLD / DRONE / arpege tenu) : moyenne de la hauteur de chaque note sur plusieurs trames
    // d'analyse (1,3 ms chacune) ; une note n'est gardee que si elle est presente dans la majorite des trames
    void captureBegin() { cap.clear(); capFrames = 0; capturing = true; }
    int captureFrames() const { return capFrames; }
    int captureEnd (Note* out, int maxN)
    {
        capturing = false;
        int n = 0;
        if (capFrames <= 0) return 0;
        // une meme note mesuree tantot dans une bande, tantot dans la voisine : les candidats a moins de 40 cents
        // les uns des autres sont reunis
        std::vector<Cand> c = cap;
        std::sort (c.begin(), c.end(), [] (const Cand& x, const Cand& y) { return x.sumLog / (float) x.cnt < y.sumLog / (float) y.cnt; });
        std::vector<Cand> merged;
        for (auto& k : c)
        {
            if (! merged.empty())
            {
                auto& b = merged.back();
                if (std::abs (k.sumLog / (float) k.cnt - b.sumLog / (float) b.cnt) < 0.035f) { b.sumLog += k.sumLog; b.sumA += k.sumA; b.cnt += k.cnt; continue; }
            }
            merged.push_back (k);
        }
        c = merged;
        for (auto& k : c) k.cnt = std::max (1, k.cnt);
        std::sort (c.begin(), c.end(), [] (const Cand& x, const Cand& y) { return x.sumA / (float) x.cnt > y.sumA / (float) y.cnt; });
        const float topA = c.empty() ? 0.0f : c.front().sumA / (float) std::max (1, c.front().cnt);
        // candidats assez presents (40 % des trames) et assez forts (-20 dB sous la note la plus forte)
        std::vector<Note> cand, weak;
        for (auto& k : c)
        {
            const float a = k.sumA / (float) k.cnt, f = std::exp2 (k.sumLog / (float) k.cnt);
            if ((float) k.cnt >= 0.20f * (float) capFrames && a >= 0.05f * topA && f >= 38.0f) weak.push_back ({ f, a });
            if ((float) k.cnt < 0.40f * (float) capFrames) continue;
            if (a < 0.10f * topA) continue;
            cand.push_back ({ f, a });
        }
        // fondamentale faible d'une corde grave (quinte d'un power chord) : son 2e ou 3e harmonique passe pour une
        // note ; si la fondamentale a ete vue assez souvent, c'est elle la note
        for (auto& q : cand)
            for (auto& lo : weak)
            {
                const float r = q.f / lo.f, m = std::round (r);
                if (m >= 2.0f && m <= 3.0f && std::abs (r / m - 1.0f) < 0.02f) { q.f /= m; break; }   // hauteur prise sur l'harmonique (plus juste)
                if (m >= 4.0f && m <= 8.0f && std::abs (r / m - 1.0f) < 0.02f + 0.0008f * m && lo.a > 0.05f * q.a) { q.a = -1.0f; break; }   // 4e a 8e harmonique : pas une note
            }
        cand.erase (std::remove_if (cand.begin(), cand.end(), [] (const Note& x) { return x.a < 0.0f; }), cand.end());
        // doublons (meme note retrouvee par deux chemins) : on garde le plus fort
        std::sort (cand.begin(), cand.end(), [] (const Note& x, const Note& y) { return x.a > y.a; });
        {
            std::vector<Note> u;
            for (auto& q : cand)
            {
                bool dup = false;
                for (auto& v : u) if (std::abs (std::log2 (q.f / v.f)) < 0.03f) dup = true;
                if (! dup) u.push_back (q);
            }
            cand = u;
        }
#ifdef CAP_DEBUG
        for (auto& k : c) std::printf ("   cand %.1f Hz cnt %d/%d a %.4f\n", std::exp2 (k.sumLog / (float) k.cnt), k.cnt, capFrames, k.sumA / (float) k.cnt);
#endif
        // du grave vers l'aigu : un harmonique (x2 a x32, inharmonicite comprise) d'une note plus grave deja retenue
        // n'est pas une note (classement hesitant pendant la capture : 3e harmonique d'une corde pris pour une note)
        std::sort (cand.begin(), cand.end(), [] (const Note& x, const Note& y) { return x.f < y.f; });
        std::vector<Note> kept;
        for (auto& q : cand)
        {
            bool harm = false;
            for (auto& lo : kept)
            {
                const float r = q.f / lo.f, m = std::round (r);
                if (m >= 2.0f && m <= 32.0f && std::abs (r / m - 1.0f) < 0.02f + 0.0008f * m && lo.a > 0.05f * q.a) harm = true;
            }
            if (! harm) kept.push_back (q);
        }
        // six notes au plus (une par corde) : les plus fortes
        std::sort (kept.begin(), kept.end(), [] (const Note& x, const Note& y) { return x.a > y.a; });
        for (auto& q : kept) { if (n >= maxN) break; out[n++] = q; }
        std::sort (out, out + n, [] (const Note& x, const Note& y) { return x.f < y.f; });
        return n;
    }

private:
    struct Cand { float lastLog, sumLog, sumA; int cnt; };
    std::vector<Cand> cap; int capFrames = 0; bool capturing = false;
    std::vector<Note> snap;
    void updateSnapshot()
    {
        snap.clear();
        DecimatedBank* bk[2] = { &low, &high };
        for (int p : roots)
        {
            const auto& q = pk[(size_t) p];
            if (q.f < 25.0f || q.f > 1400.0f) continue;                  // hors de la tessiture d'une guitare (ou mesure pas encore etablie)
            if (bk[q.bank]->bank.fundCount (q.k) < 2.0f) continue;
            // hauteur affinee par les harmoniques de la note (bandes plus etroites en proportion : mesure plus stable
            // quand la fondamentale partage sa bande avec une autre corde)
            float num = q.a * q.f, den = q.a;
            for (size_t j = 0; j < pk.size(); ++j)
            {
                const auto& h = pk[j];
                if (h.root != p || (int) j == p) continue;
                const float m = std::round (h.f / q.f);
                if (m < 2.0f || m > 8.0f || std::abs (h.f / (m * q.f) - 1.0f) > 0.015f) continue;
                num += h.a * h.f / m; den += h.a;
            }
            snap.push_back ({ num / den, std::sqrt (en[(size_t) p]) });
        }
        std::sort (snap.begin(), snap.end(), [] (const Note& x, const Note& y) { return x.f < y.f; });
        if (! capturing || snap.empty()) { if (capturing) ++capFrames; return; }
        ++capFrames;
        for (auto& nn : snap)
        {
            const float lf = std::log2 (std::max (1.0f, nn.f));
            Cand* best = nullptr; float bd = 0.035f;                    // ~40 cents : meme note (vibrato, bend leger)
            for (auto& k : cap) { const float d = std::abs (k.lastLog - lf); if (d < bd) { bd = d; best = &k; } }
            if (best) { best->lastLog = lf; best->sumLog += lf; best->sumA += nn.a; ++best->cnt; }
            else if (cap.size() < 16) cap.push_back ({ lf, lf, nn.a, 1 });
        }
    }

    // moteur POLY : parmi les pics du spectre (toutes cordes confondues), un pic est l'harmonique d'un pic plus grave
    // si son rapport de frequence est entier (2 a 16, a 2,5 % pres, inharmonicite des cordes comprise) et que ce pic
    // plus grave n'est pas negligeable ; sinon c'est la fondamentale d'une note. Chaque note recoit l'energie de
    // tous ses harmoniques (fondamentale faible des cordes graves : la note garde son niveau).
    struct Pk { float f, a; int bank, k, root; float grow; bool was; };
    void classify()
    {
        pk.clear();
        DecimatedBank* bk[2] = { &low, &high };
        float maxA = 0.0f;
        for (int b = 0; b < 2; ++b)
        {
            auto& B = bk[b]->bank;
            for (int k = 0; k < B.size(); ++k)
                if (B.isPeak (k)) { pk.push_back ({ B.freqOf (k), B.ampOf (k), b, k, -1, B.growthOf (k), B.wasRoot (k) }); maxA = std::max (maxA, B.ampOf (k)); }
        }
        // partiels faibles (plus de 34 dB sous le plus fort) : ni notes, ni energie (souffle, residus d'attaque)
        pk.erase (std::remove_if (pk.begin(), pk.end(), [maxA] (const Pk& x) { return x.a < 0.02f * maxA; }), pk.end());
        std::sort (pk.begin(), pk.end(), [] (const Pk& x, const Pk& y) { return x.f < y.f; });
        const int P = (int) pk.size();
        en.assign ((size_t) P, 0.0f);
        for (int p = 0; p < P; ++p)
        {
            int best = -1; float bestA = 0.0f;
            for (int q = 0; q < p; ++q)
            {
                if (pk[(size_t) q].root != q) continue;                    // seulement les fondamentales deja trouvees
                const float r = pk[(size_t) p].f / std::max (1.0f, pk[(size_t) q].f);
                const float n = std::round (r);
                if (n < 2.0f || n > 24.0f || std::abs (r / n - 1.0f) > 0.025f) continue;
                if (pk[(size_t) q].a < 0.015f * pk[(size_t) p].a) continue;
                // une note deja installee le reste tant qu'elle sonne (pas de va-et-vient entre note et harmonique), sauf
                // si la frequence plus grave est elle-meme en train d'arriver (fondamentale lente d'une corde tres grave)
                if (pk[(size_t) p].was && pk[(size_t) q].grow < 1.3f && n > 2.0f) continue;   // l'octave se fond toujours
                // ce partiel vient d'apparaitre alors que la note grave ne bouge pas : c'est une nouvelle corde (quinte,
                // octave jouee par-dessus une corde grave qui sonne), pas un harmonique
                if (pk[(size_t) p].grow > 1.7f && pk[(size_t) q].grow < 1.25f) continue;
                if (pk[(size_t) q].a > bestA) { bestA = pk[(size_t) q].a; best = q; }
            }
            // au-dessus de 1,4 kHz (plus haut que la plus haute note d'une guitare) un pic n'est jamais une note
            if (best < 0 && pk[(size_t) p].f > 1400.0f) { pk[(size_t) p].root = -2; continue; }
            pk[(size_t) p].root = best < 0 ? p : best;
            const float a = pk[(size_t) p].a;
            en[(size_t) pk[(size_t) p].root] += a * a;
        }
        // polyphonie : les 6 notes les plus fortes (une par corde) ; une note doit etre confirmee 2 fois de suite (2,7 ms)
        // avant de parler : aucune note fantome sur le clic d'une attaque
        roots.clear();
        for (int p = 0; p < P; ++p) if (pk[(size_t) p].root == p) roots.push_back (p);
        std::sort (roots.begin(), roots.end(), [this] (int x, int y) { return en[(size_t) x] > en[(size_t) y]; });
        if (roots.size() > 6) roots.resize (6);
        for (int b = 0; b < 2; ++b) bk[b]->bank.beginFund();
        for (int p : roots) bk[pk[(size_t) p].bank]->bank.markFund (pk[(size_t) p].k, std::sqrt (en[(size_t) p]));
        for (int b = 0; b < 2; ++b) bk[b]->bank.endFund();
        updateSnapshot();
    }
    void clearFund()
    {
        DecimatedBank* bk[2] = { &low, &high };
        for (int b = 0; b < 2; ++b) { auto& B = bk[b]->bank; B.beginFund(); B.endFund(); }
        snap.clear();
    }
    std::vector<Pk> pk; std::vector<float> en; std::vector<int> roots; bool polyWas = false;
    DecimatedBank low, high;
    int comp = 0, dp = 0;
    std::vector<float> delay[4], scratch[4], hiOut[4];
};

} } // namespace synthetika::octbank
