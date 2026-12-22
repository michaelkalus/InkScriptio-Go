// wav_rescue - zachrana nahravek prerusenych vypadkem napajeni (*.wav.part).
// Jen stdio/POSIX, testovatelne na pocitaci.
//
// Zachrani se .part, ktery ma aspon 1 s zvuku a nedokoncenou hlavicku
// (data_size == 0): hlavicka se dopocita podle velikosti a soubor se prejmenuje
// na .wav. Cas souboru zustava (= posledni prubezne ulozeni).
//
// Nic se nikdy nemaze. Beze zmeny zustane:
//   - .part vedle existujiciho .wav,
//   - prazdny, kratsi nez 1 s nebo cizi soubor,
//   - .part s UZ DOKONCENOU hlavickou: po prerusenem rename muze na FAT sdilet
//     data s .wav, ktery nekdo mezitim smazal (data uz muzou patrit jinemu souboru).
#pragma once

#include <stdbool.h>

// Jeden soubor "<neco>.wav.part". true = zachranen (existuje .wav).
bool wav_rescue_file(const char *part_path);

// Vsechny .wav.part v adresari. Vraci pocet zachranenych. Volat pred startem
// nahravani a fronty.
int wav_rescue_dir(const char *dir);
