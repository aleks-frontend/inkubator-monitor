#include "nadzor.h"

// Novo stanje mora da potraje POTVRDA ms pre nego što pošaljemo poruku,
// da jedno pogrešno merenje ili kratko otvaranje inkubatora ne bi slali poruke.
static const uint32_t POTVRDA = 30000;                 // ms (30 s)
static const uint32_t PONAVLJANJE = 15UL * 60 * 1000;  // ms: podsetnik na 15 min dok uzbuna traje
static const float HISTEREZA = 0.2;                    // °C: za povratak u red treba ući malo dublje u opseg

static const float NEMA_SENZORA = -127.0;  // biblioteka vraća -127 kad ne razume senzor
static const float NIJE_IZMERIO = 85.0;    // početna vrednost u senzoru: merenje nije završeno

Nadzor::Nadzor(float donjaGranica, float gornjaGranica)
    : donja_(donjaGranica), gornja_(gornjaGranica) {}

bool Nadzor::greskaSenzora(float t) { return t == NEMA_SENZORA || t == NIJE_IZMERIO; }

std::string Nadzor::broj(float v) {
  if (v == (int)v) return std::to_string((int)v);
  // Isto kao Arduino String(v, 1): dodaj 0,05 pa odseci, tj. polovina ide naviše (20,25 -> 20,3).
  // printf("%.1f") bi dao 20,2, a senzor (korak 0,0625 °C) često vrati baš x,25.
  bool minus = v < 0;
  double a = (minus ? -(double)v : (double)v) + 0.05;
  long cele = (long)a;
  int desetine = (int)((a - cele) * 10);
  return (minus ? "-" : "") + std::to_string(cele) + "," + std::to_string(desetine);
}

std::string Nadzor::opseg() const {
  return "(cilj " + broj(donja_) + "–" + broj(gornja_) + " °C)";
}

// 47 min, 2 h 5 min
static std::string trajanjeTekst(uint32_t ms) {
  uint32_t min = ms / 60000;
  if (min < 60) return std::to_string(min) + " min";
  return std::to_string(min / 60) + " h " + std::to_string(min % 60) + " min";
}

std::string Nadzor::opisUzbune(Stanje s, float t) const {
  std::string temp = greskaSenzora(t) ? "" : ": " + broj(t) + " °C " + opseg();
  if (s == TOPLO) return "🔥 Prevruće je" + temp + "\nPilići se kuvaju, proveri grejač!";
  if (s == HLADNO) return "🥶 Prehladno je" + temp + "\nPilićima je zima, proveri grejač!";
  return "🙈 Senzor se ne javlja! Proveri žice termometra.";
}

Nadzor::Stanje Nadzor::trenutnoStanje(float t) const {
  if (greskaSenzora(t)) return BEZ_SENZORA;
  float donja = donja_, gornja = gornja_;
  // Histereza: ako je uzbuna već poslata, 20,95 ↔ 21,05 ne sme da šalje poruke naizmenično
  if (prijavljeno_ == HLADNO) donja += HISTEREZA;
  if (prijavljeno_ == TOPLO) gornja -= HISTEREZA;
  if (t < donja) return HLADNO;
  if (t > gornja) return TOPLO;
  return U_REDU;
}

Odluka Nadzor::merenje(uint32_t sad, float t) {
  Odluka odluka;
  // Lampica reaguje odmah, bez potvrde i histereze
  odluka.uzbuna = greskaSenzora(t) || t < donja_ || t > gornja_;

  Stanje s = trenutnoStanje(t);
  if (s != kandidat_) {
    kandidat_ = s;
    kandidatOd_ = sad;
  }

  if (kandidat_ != prijavljeno_ && sad - kandidatOd_ >= POTVRDA) {
    // Stanje se promenilo i potrajalo je dovoljno dugo
    if (kandidat_ == U_REDU) {
      odluka.poruke.push_back("🐣 Sve je opet u redu: " + broj(t) + " °C " + opseg() +
                              "\nUzbuna je trajala " + trajanjeTekst(sad - pocetakUzbune_) + ".");
    } else {
      if (prijavljeno_ == U_REDU) pocetakUzbune_ = kandidatOd_;  // uzbuna tek počinje
      odluka.poruke.push_back(opisUzbune(kandidat_, t));
      poslednjeUpozorenje_ = sad;
    }
    prijavljeno_ = kandidat_;
  } else if (prijavljeno_ != U_REDU && sad - poslednjeUpozorenje_ >= PONAVLJANJE) {
    // Uzbuna i dalje traje: podseti, ali ne češće od PONAVLJANJE
    odluka.poruke.push_back("⏰ Uzbuna traje već " + trajanjeTekst(sad - pocetakUzbune_) + "\n" +
                            opisUzbune(prijavljeno_, t));
    poslednjeUpozorenje_ = sad;
  }
  return odluka;
}
