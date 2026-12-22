// mic_level - uroven mikrofonu pri nahravani a varovani (cista logika).
// Hodnoty jsou v dBFS: 0 = plny rozsah, MIC_DB_MIN = ticho.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MIC_DB_MIN         (-60)

// Zmereno na desce 2026-12-22 (zisk 34.5 dB): bezna rec spicky -31 az -36 a uroven
// -43 az -50, ticha mistnost uroven -59 az -60, stisk tlacitka spicka az 0,
// rec ze 2-3 m spicky do -40 a uroven do -53, sepot -55 az -60 (jako ticho).
#define MIC_SILENCE_DB     (-55)     // efektivni uroven pod timto = nic neslysime
#define MIC_SILENCE_SHOW_MS 6000     // napis na rozsvicenem displeji
#define MIC_SILENCE_MS     20000     // rozsvitit zhasnuty displej
#define MIC_LOUD_DB        (-1)      // spicka u stropu = zkresleni
#define MIC_LOUD_BLOCKS    3         // tolik prebuzenych bloku ...
#define MIC_LOUD_WINDOW_MS 2000      // ... behem teto doby
#define MIC_LOUD_HOLD_MS   3000      // varovani potom jeste chvili sviti
#define MIC_PEAK_HOLD_MS   1500      // znacka posledni spicky

#define MIC_SPEECH_DB      (-57)     // blok s touto urovni se pocita do hodnoceni
#define MIC_IGNORE_BACK    10        // udalost prijde az po pusteni tlacitka
#define MIC_IGNORE_AHEAD   4
#define MIC_RATE_BLOCKS    48        // hodnoti se poslednich ~6 s
#define MIC_RATE_MIN       8         // aspon ~1 s reci, jinak hodnoceni neni
#define MIC_RATE_WEAK_DB   (-42)     // hlasitejsi cast reci ma spicky pod timto = slabe

typedef enum { MIC_RATE_NONE = 0, MIC_RATE_WEAK, MIC_RATE_GOOD } mic_rate_t;

typedef enum { MIC_WARN_NONE = 0, MIC_WARN_SILENCE, MIC_WARN_LOUD } mic_warn_t;

typedef struct {
    int hold_db;            // znacka spicky
    mic_warn_t warn;
    int silent_ms;
    int hold_ms;
    int loud_blocks;
    int loud_window_ms;
    int loud_hold_ms;
    int8_t speech[MIC_RATE_BLOCKS];   // spicky bloku s reci, 1 = blok bez reci
    int speech_pos;
    int ignore;                       // tolik dalsich bloku nehodnotit
} mic_monitor_t;

// Spicka a efektivni uroven bloku (bez stejnosmerne slozky).
void mic_level_measure(const int16_t *pcm, size_t n, int *peak_db, int *rms_db);

// Je rec dost hlasita? Podle 80. percentilu spicek bloku s reci, takze jednotlive
// rany (tlacitko, bouchnuti) hodnoceni neovlivni.
mic_rate_t mic_monitor_rate(const mic_monitor_t *m);

void mic_monitor_init(mic_monitor_t *m);

// Stisk tlacitka: zvuk stisku (uz probehly i dozvuk) nepocitat do hodnoceni.
void mic_monitor_ignore(mic_monitor_t *m);

// Zpracuje blok dlouhy ms. true = prave zacalo ticho (rozsvitit displej).
bool mic_monitor_feed(mic_monitor_t *m, int peak_db, int rms_db, int ms);
