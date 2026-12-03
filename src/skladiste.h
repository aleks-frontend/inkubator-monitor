// Istorija na flešu: svaki segment je fajl /i<broj> u LittleFS-u (particija "spiffs" od 128 KB
// iz min_spiffs.csv). LittleFS čuva fajl tek pri zatvaranju, i to celog ili nimalo, pa nestanak
// struje usred upisa ostavlja segment kakav je bio.
// Tanak adapter: logika je u lib/istorija, a ovo se proverava ručno na pločici.
#pragma once
#include "istorija.h"

class LittleFsSkladiste : public Skladiste {
 public:
  // Montira LittleFS. Prazan ili neispravan fleš se formatira (istorija počinje iz početka).
  bool pokreni();

  std::vector<uint32_t> segmenti() override;
  size_t velicina(uint32_t segment) override;
  size_t procitaj(uint32_t segment, size_t od, int16_t* tacke, size_t n) override;
  bool dopisi(uint32_t segment, const int16_t* tacke, size_t n) override;
  void obrisi(uint32_t segment) override;

 private:
  bool radi_ = false;
};
