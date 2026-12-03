#include "nadzor.h"
#include "vreme.h"

// Novo stanje mora da potraje POTVRDA ms pre nego što pošaljemo poruku,
// da jedno pogrešno merenje ili kratko otvaranje inkubatora ne bi slali poruke.
static const uint32_t POTVRDA = 30000;                 // ms (30 s)
static const uint32_t PONAVLJANJE = 15UL * 60 * 1000;  // ms: podsetnik na 15 min dok uzbuna traje
static const float HISTEREZA = 0.2;                    // °C: za povratak u red treba ući malo dublje u opseg

static const int DANA_CIKLUSA = 21;   // koliko traje inkubacija kokošjih jaja
static const time_t DAN = 24 * 60 * 60;  // s
// Pločica čuva znak života na svaki minut, a restart traje sekunde: duži razmak je period
// kad pločica nije radila
static const int64_t NAJDUZI_RAZMAK = 2 * 60;  // s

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
static std::string trajanjeMinuta(uint64_t min) {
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

static const char* const POCNI = "pocni";
static const char* const ZAVRSI = "zavrsi";
static const char* const NASTAVI = "nastavi";

bool akcijaIzPodatka(const std::string& podatak, Akcija& a) {
  if (podatak == POCNI) a = Akcija::POCNI;
  else if (podatak == ZAVRSI) a = Akcija::ZAVRSI;
  else if (podatak == NASTAVI) a = Akcija::NASTAVI;
  else return false;
  return true;
}

static Dugme dugmePocni() { return {"▶️ Počni ciklus", POCNI}; }
static Dugme dugmeZavrsi() { return {"⏹ Završi ciklus", ZAVRSI}; }
static Dugme dugmeNastavi() { return {"▶️ Nastavi", NASTAVI}; }

// "Ciklus aktivan, dan 5 od 21" ili "Nema aktivnog ciklusa"
std::string Nadzor::stanjeTekst(time_t sad) const {
  return ciklus_.aktivan ? "Ciklus aktivan" + danTekst(sad) : "Nema aktivnog ciklusa";
}

// "🐥 20,3 °C, u opsegu (cilj 19–21 °C)"
std::string Nadzor::temperaturaTekst(float t) const {
  if (greskaSenzora(t)) return "🙈 Senzor se ne javlja, ne znam temperaturu " + opseg() + ".";
  if (t < donja_) return "🥶 " + broj(t) + " °C, ispod opsega " + opseg();
  if (t > gornja_) return "🔥 " + broj(t) + " °C, iznad opsega " + opseg();
  return "🐥 " + broj(t) + " °C, u opsegu " + opseg();
}

Odgovor Nadzor::status(time_t sad, float t) const {
  Odgovor o;
  o.tekst = "📋 " + stanjeTekst(sad) + ". Uzbune su " +
            (ciklus_.aktivan ? "uključene" : "isključene") + ".\n" + temperaturaTekst(t);
  o.dugmad.push_back(ciklus_.aktivan ? dugmeZavrsi() : dugmePocni());
  return o;
}

std::string Nadzor::temp(time_t sad, float t) const {
  return temperaturaTekst(t) + "\n📋 " + stanjeTekst(sad) + ".";
}

Pozdrav Nadzor::paljenje(time_t sad, uint32_t sadMs, bool ukljucenje,
                         int64_t poslednjiZivot) const {
  Pozdrav p;
  if (vremeJePoznato(sad) && vremeJePoznato(poslednjiZivot)) {
    int64_t upaljena = vremeUnazad(sad, sadMs, 0);
    if (upaljena - poslednjiZivot > NAJDUZI_RAZMAK) {
      p.imaPrekid = true;
      p.prekid.od = poslednjiZivot;
      p.prekid.do_ = upaljena;
      p.prekid.bezStruje = ukljucenje;
    }
  }

  Odgovor& o = p.poruka;
  // Struja se vratila posle rada (a ne prvo uključenje ili kratko izvlačenje)
  bool strujaSeVratila = ukljucenje && (p.imaPrekid || (vremeJePoznato(poslednjiZivot) &&
                                                         !vremeJePoznato(sad)));
  if (p.imaPrekid) {
    // Zaokruženo na minut: znak života je star najviše minut
    std::string trajanje = trajanjeMinuta((uint64_t)(p.prekid.do_ - p.prekid.od + 30) / 60);
    o.tekst = ukljucenje ? "🔌 Struja se vratila, nije je bilo " + trajanje + ". "
                         : "🔄 Restartovao sam se, nisam radio " + trajanje + ". ";
  } else if (strujaSeVratila) {
    o.tekst = "🔌 Struja se vratila. ";  // radila je ranije, ali bez NTP-a ne znamo koliko je stajala
  } else {
    o.tekst = ukljucenje ? "🔌 Uključen sam. " : "🔄 Restartovao sam se. ";
  }
  if (!ciklus_.aktivan) {
    o.tekst += "Nema aktivnog ciklusa. Da li počinjemo?";
    o.dugmad.push_back(dugmePocni());
    return p;
  }
  o.tekst += "Ciklus se nastavlja" + danTekst(sad) + ".\nPratim temperaturu " + opseg() + ".";
  // Možda je inkubator namerno ugašen na kraju ciklusa: ponudi da se ciklus završi
  if (strujaSeVratila) {
    o.dugmad.push_back(dugmeZavrsi());
    o.dugmad.push_back(dugmeNastavi());
  }
  return p;
}

// ", dan 5 od 21": prvih 24 h od početka je dan 1. Prazno dok tačno vreme nije poznato.
std::string Nadzor::danTekst(time_t sad) const {
  if (!vremeJePoznato(sad)) return "";
  int64_t proslo = sad > ciklus_.pocetak ? sad - ciklus_.pocetak : 0;
  return ", dan " + std::to_string(proslo / DAN + 1) + " od " + std::to_string(DANA_CIKLUSA);
}

Odgovor Nadzor::akcija(Akcija a, time_t sad) {
  Odgovor o;
  if (a == Akcija::POCNI) {
    if (ciklus_.aktivan) {
      o.tekst = "ℹ️ Ciklus već traje" + danTekst(sad) + ".";
      return o;
    }
    if (!vremeJePoznato(sad)) {
      o.tekst = "⏳ Još ne znam tačno vreme, pa ne mogu da brojim dane ciklusa. "
                "Pokušaj ponovo za minut.";
      o.dugmad.push_back(dugmePocni());
      return o;
    }
    ciklus_.aktivan = true;
    ciklus_.pocetak = sad;
    o.promena = true;
    o.tekst = "▶️ Ciklus je počeo" + danTekst(sad) + ".\nPratim temperaturu " + opseg() +
              " i javljam uzbune.";
    return o;
  }

  if (a == Akcija::NASTAVI) {  // ništa se ne menja, samo potvrda
    o.tekst = ciklus_.aktivan ? "👍 Ciklus se nastavlja" + danTekst(sad) + "."
                              : "ℹ️ Nema aktivnog ciklusa.";
    return o;
  }

  if (!ciklus_.aktivan) {
    o.tekst = "ℹ️ Nema aktivnog ciklusa, nema šta da se završi.";
    return o;
  }
  o.tekst = "⏹ Ciklus je završen" + danTekst(sad) + ".\n"
            "Uzbune su isključene, a merenje i grafik rade i dalje.";
  ciklus_.aktivan = false;
  o.promena = true;
  // Uzbuna iz ovog ciklusa se zaboravlja: sledeći ciklus kreće od „sve je u redu“
  prijavljeno_ = kandidat_ = U_REDU;
  return o;
}

Odluka Nadzor::merenje(uint32_t sad, float t) {
  Odluka odluka;
  if (!ciklus_.aktivan) return odluka;  // nema ciklusa: merimo, ali ne uzbunjujemo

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
                              "\nUzbuna je trajala " + trajanjeMinuta((sad - pocetakUzbune_) / 60000) + ".");
    } else {
      if (prijavljeno_ == U_REDU) pocetakUzbune_ = kandidatOd_;  // uzbuna tek počinje
      odluka.poruke.push_back(opisUzbune(kandidat_, t));
      poslednjeUpozorenje_ = sad;
    }
    prijavljeno_ = kandidat_;
  } else if (prijavljeno_ != U_REDU && sad - poslednjeUpozorenje_ >= PONAVLJANJE) {
    // Uzbuna i dalje traje: podseti, ali ne češće od PONAVLJANJE
    odluka.poruke.push_back("⏰ Uzbuna traje već " + trajanjeMinuta((sad - pocetakUzbune_) / 60000) + "\n" +
                            opisUzbune(prijavljeno_, t));
    poslednjeUpozorenje_ = sad;
  }
  return odluka;
}
