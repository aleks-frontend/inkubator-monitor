#include "skladiste.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <cstdlib>

static String putanja(uint32_t segment) { return "/i" + String(segment); }

bool LittleFsSkladiste::pokreni() {
  radi_ = LittleFS.begin(true);  // true: ako ne može da se montira, formatiraj
  if (radi_) {
    Serial.printf("Fleš: istorija zauzima %u od %u KB\n",
                  (unsigned)(LittleFS.usedBytes() / 1024), (unsigned)(LittleFS.totalBytes() / 1024));
  } else {
    Serial.println("Greska: fleš (LittleFS) ne radi, istorija se neće čuvati posle restarta.");
  }
  return radi_;
}

// Samo fajlovi oblika i<broj>; ostale ne diramo
std::vector<uint32_t> LittleFsSkladiste::segmenti() {
  std::vector<uint32_t> s;
  if (!radi_) return s;
  File dir = LittleFS.open("/");
  if (!dir) return s;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    const char* ime = f.name();
    if (ime[0] == '/') ime++;
    char* kraj;
    if (ime[0] == 'i' && ime[1] >= '0' && ime[1] <= '9') {
      unsigned long broj = strtoul(ime + 1, &kraj, 10);
      if (*kraj == '\0' && !f.isDirectory()) s.push_back((uint32_t)broj);
    }
  }
  return s;
}

size_t LittleFsSkladiste::velicina(uint32_t segment) {
  if (!radi_ || !LittleFS.exists(putanja(segment))) return 0;
  File f = LittleFS.open(putanja(segment), FILE_READ);
  if (!f) return 0;
  size_t bajtova = f.size();
  f.close();
  if (bajtova % sizeof(int16_t)) {  // pola tačke: nije naš zapis, dopisivanje bi pomerilo sve posle
    LittleFS.remove(putanja(segment));
    return 0;
  }
  return bajtova / sizeof(int16_t);
}

size_t LittleFsSkladiste::procitaj(uint32_t segment, size_t od, int16_t* tacke, size_t n) {
  if (!radi_ || !LittleFS.exists(putanja(segment))) return 0;
  File f = LittleFS.open(putanja(segment), FILE_READ);
  if (!f || !f.seek(od * sizeof(int16_t))) return 0;
  return f.read((uint8_t*)tacke, n * sizeof(int16_t)) / sizeof(int16_t);
}

bool LittleFsSkladiste::dopisi(uint32_t segment, const int16_t* tacke, size_t n) {
  if (!radi_) return false;
  File f = LittleFS.open(putanja(segment), FILE_APPEND);
  if (!f) return false;
  size_t upisano = f.write((const uint8_t*)tacke, n * sizeof(int16_t));
  f.close();  // tek ovde LittleFS trajno upisuje promenu
  if (upisano != n * sizeof(int16_t)) {
    Serial.println("Greska: upis istorije na fleš nije uspeo.");
    return false;
  }
  return true;
}

void LittleFsSkladiste::obrisi(uint32_t segment) {
  if (radi_) LittleFS.remove(putanja(segment));
}
