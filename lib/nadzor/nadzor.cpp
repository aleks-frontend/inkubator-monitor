#include "nadzor.h"
#include "vreme.h"

// Novo stanje mora da potraje POTVRDA ms pre nego što pošaljemo poruku,
// da jedno pogrešno merenje ili kratko otvaranje inkubatora ne bi slali poruke.
static const uint32_t POTVRDA = 30000;                 // ms (30 s)
static const uint32_t PONAVLJANJE = 15UL * 60 * 1000;  // ms: podsetnik na 15 min dok uzbuna traje
static const float HISTEREZA = 0.2;                    // °C: za povratak u red treba ući malo dublje u opseg

// Inkubator se zagreva satima; ako ni posle ovoliko nije u opsegu, grejač verovatno ne radi
static const int64_t SAT = 60 * 60;                  // s
static const uint32_t SAT_MS = SAT * 1000;           // ms
static const int64_t ROK_ZAGREVANJA = 6 * SAT;

// Prepoznavanje ciklusa bez korisnika. Kad korisnik ne odgovori, sistem bira nadzor uključen.
// Nema ciklusa, a temperatura pređe ovoliko ispod donje granice (naviše): inkubator je upaljen
static const float PRAG_ZAGREVANJA = 5.0;  // °C ispod donje granice
// Posle predloga bez odgovora: ovoliko u opsegu bez prekida i ciklus počinje sam
static const uint32_t SAM_POCINJE = 1 * SAT_MS;
// Predlog bez odgovora, pa je inkubator ovoliko dugo ispod praga: ugašen je, predlog se zaboravlja
// (kratak pad ispod praga, npr. otvaranje ili restart, ne briše oznaku)
static const uint32_t UGASEN_POSLE_PREDLOGA = 1 * SAT_MS;
// Aktivan ciklus, a inkubator je ovoliko sati hladan: jednom pitaj da li je ciklus završen.
// Ciklus se nikad ne zatvara sam zbog hladnoće ili greške senzora.
static const uint32_t HLADNO_PITAJ_SATI = 3;

static const int DANA_CIKLUSA = 21;   // koliko traje inkubacija kokošjih jaja
// Ljudi zaborave da zatvore ciklus: od dana 21 podsetnik jednom dnevno, a dana 25 se zatvara sam
static const int DAN_PODSETNIKA = DANA_CIKLUSA;
static const int DAN_ZATVARANJA = 25;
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

static const char* const UZBUNE_ISKLJUCENE = "Uzbune su isključene, a merenje i grafik rade i dalje.";

std::string Nadzor::opisUzbune(Stanje s, time_t sad, float t) const {
  std::string temp = greskaSenzora(t) ? "" : ": " + broj(t) + " °C " + opseg();
  // Hladno u zagrevanju javlja se tek posle roka: grejač verovatno ne radi
  if (s == HLADNO && ciklus_.faza == Faza::ZAGREVANJE)
    return "⏰ Inkubator se zagreva već " + std::to_string((sad - ciklus_.pocetak) / SAT) +
           " h, a temperatura je i dalje ispod opsega" + temp + "\nProveri grejač!";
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
static Dugme dugmeNeNastavi() { return {"Ne, nastavi", NASTAVI}; }

// "Ciklus aktivan, dan 5 od 21", "Zagrevanje, traje 2 h 5 min" ili "Nema aktivnog ciklusa"
std::string Nadzor::stanjeTekst(time_t sad) const {
  if (ciklus_.faza == Faza::ZAGREVANJE) return "Zagrevanje" + trajanjeZagrevanja(sad);
  return ciklus_.traje() ? "Ciklus aktivan" + danTekst(sad) : "Nema aktivnog ciklusa";
}

// ", traje 2 h 5 min" od „Počni“. Prazno dok tačno vreme nije poznato.
std::string Nadzor::trajanjeZagrevanja(time_t sad) const {
  if (!vremeJePoznato(sad) || sad < ciklus_.pocetak) return "";
  return ", traje " + trajanjeMinuta((uint64_t)(sad - ciklus_.pocetak) / 60);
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
  const char* uzbune = ciklus_.faza == Faza::ZAGREVANJE
                           ? "uključene, osim „hladno“ dok temperatura ne uđe u opseg"
                       : ciklus_.traje() ? "uključene"
                                         : "isključene";
  o.tekst = "📋 " + stanjeTekst(sad) + ". Uzbune su " + uzbune + ".\n" + temperaturaTekst(t);
  o.dugmad.push_back(ciklus_.traje() ? dugmeZavrsi() : dugmePocni());
  return o;
}

std::string Nadzor::temp(time_t sad, float t) const {
  return temperaturaTekst(t) + "\n📋 " + stanjeTekst(sad) + ".";
}

std::string Nadzor::prikaz(time_t sad) const {
  if (ciklus_.faza == Faza::ZAGREVANJE) return "Zagrevanje";
  if (!ciklus_.traje()) return "Nema aktivnog ciklusa";
  int d = brojDana(sad);
  if (!d) return "Ciklus aktivan";
  return "Dan " + std::to_string(d) + " od " + std::to_string(DANA_CIKLUSA);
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
  if (!ciklus_.traje()) {
    o.tekst += "Nema aktivnog ciklusa. Da li počinjemo?";
    o.dugmad.push_back(dugmePocni());
    return p;
  }
  if (ciklus_.faza == Faza::ZAGREVANJE) {
    o.tekst += "Zagrevanje se nastavlja" + trajanjeZagrevanja(sad) +
               ".\nJaviću kad temperatura uđe u opseg " + opseg() + ".";
  } else {
    o.tekst += "Ciklus se nastavlja" + danTekst(sad) + ".\nPratim temperaturu " + opseg() + ".";
  }
  // Možda je inkubator namerno ugašen (kraj ciklusa ili odustajanje): ponudi da se ciklus završi
  if (strujaSeVratila) {
    o.dugmad.push_back(dugmeZavrsi());
    o.dugmad.push_back(dugmeNastavi());
  }
  return p;
}

// Dan aktivnog ciklusa: prvih 24 h od početka je dan 1. 0 dok tačno vreme nije poznato,
// i dok traje zagrevanje (dan 1 počinje kad se ono završi).
int Nadzor::brojDana(time_t sad) const {
  if (ciklus_.faza != Faza::AKTIVAN || !vremeJePoznato(sad)) return 0;
  int64_t proslo = sad > ciklus_.pocetak ? sad - ciklus_.pocetak : 0;
  return (int)(proslo / DAN + 1);
}

// ", dan 5 od 21", ili prazno kad brojDana vrati 0.
std::string Nadzor::danTekst(time_t sad) const {
  int d = brojDana(sad);
  if (!d) return "";
  return ", dan " + std::to_string(d) + " od " + std::to_string(DANA_CIKLUSA);
}

Odgovor Nadzor::akcija(Akcija a, time_t sad) {
  Odgovor o;
  if (a == Akcija::POCNI) {
    if (ciklus_.faza == Faza::ZAGREVANJE) {
      o.tekst = "ℹ️ Ciklus već traje: zagrevanje" + trajanjeZagrevanja(sad) + ".";
      return o;
    }
    if (ciklus_.traje()) {
      o.tekst = "ℹ️ Ciklus već traje" + danTekst(sad) + ".";
      return o;
    }
    if (!vremeJePoznato(sad)) {
      o.tekst = "⏳ Još ne znam tačno vreme, pa ne mogu da brojim dane ciklusa. "
                "Pokušaj ponovo za minut.";
      o.dugmad.push_back(dugmePocni());
      return o;
    }
    // Inkubator je na početku hladan satima: prvo se zagreva
    pocni(Faza::ZAGREVANJE, sad);
    o.promena = true;
    o.tekst = "▶️ Ciklus je počeo, inkubator se zagreva.\nJaviću kad temperatura uđe u opseg " +
              opseg() + ". Do tada ne javljam da je hladno, a ostale uzbune rade.";
    return o;
  }

  if (a == Akcija::NASTAVI) {  // ništa se ne menja, samo potvrda
    o.tekst = ciklus_.faza == Faza::ZAGREVANJE ? "👍 Zagrevanje se nastavlja."
              : ciklus_.traje()                ? "👍 Ciklus se nastavlja" + danTekst(sad) + "."
                                               : "ℹ️ Nema aktivnog ciklusa.";
    return o;
  }

  if (!ciklus_.traje()) {
    o.tekst = "ℹ️ Nema aktivnog ciklusa, nema šta da se završi.";
    return o;
  }
  o.tekst = "⏹ Ciklus je završen" + danTekst(sad) + ".\n" + UZBUNE_ISKLJUCENE;
  zatvori();
  o.promena = true;
  return o;
}

// Novi ciklus (od „Počni“ u zagrevanje, ili sam u aktivan): oznake „već poslato“ iz prošlog
// ciklusa ne važe
void Nadzor::pocni(Faza faza, int64_t pocetak) {
  Ciklus c;
  c.faza = faza;
  c.pocetak = pocetak;
  c.poceo = pocetak;  // ostaje i kad dan 1 kasnije pomeri pocetak
  ciklus_ = c;
  kandidatZaKraj_ = false;  // ako počinje zagrevanje, ono ima svoju potvrdu
  zaboraviPrepoznavanje();
}

// Kraj ciklusa (od „Završi“ ili sam, 25. dana)
void Nadzor::zatvori() {
  ciklus_ = Ciklus();
  // Uzbuna iz ovog ciklusa se zaboravlja: sledeći ciklus kreće od „sve je u redu“
  prijavljeno_ = kandidat_ = U_REDU;
  zaboraviPrepoznavanje();  // inkubator je još topao: predlog tek posle novog zagrevanja
}

// Zagrevanje se završava kad temperatura uđe u opseg i ostane u njemu POTVRDA ms.
// Tada počinje dan 1 i uzbuna „hladno“ radi.
void Nadzor::proveriKrajZagrevanja(uint32_t sadMs, time_t sad, float t, Odluka& odluka) {
  if (greskaSenzora(t) || t < donja_ || t > gornja_) {
    kandidatZaKraj_ = false;
    return;
  }
  if (!kandidatZaKraj_) {
    kandidatZaKraj_ = true;
    kandidatZaKrajOd_ = sadMs;
  }
  if (sadMs - kandidatZaKrajOd_ < POTVRDA) return;

  ciklus_.faza = Faza::AKTIVAN;
  // Bez tačnog vremena (restart bez interneta) dan 1 ostaje od „Počni“: dan može da kasni
  // nekoliko sati, ali nadzor ne sme da čeka NTP
  if (vremeJePoznato(sad)) ciklus_.pocetak = sad;
  kandidatZaKraj_ = false;
  odluka.promena = true;
  odluka.poruke.push_back("✅ Temperatura je u opsegu, nadzor je aktivan" + danTekst(sad) + ".");
}

// Prepoznavanje počinje iz početka: predlog tek kad se vidi novo zagrevanje
void Nadzor::zaboraviPrepoznavanje() {
  bioIspodPraga_ = kandidatZaPredlog_ = uOpsegu_ = ispodPraga_ = false;
}

// Nema ciklusa: kad temperatura pređe prag naviše (posle potvrde), jednom predloži ciklus.
// Bez prelaska (npr. posle „Završi“ inkubator je i dalje topao) nema ni predloga.
void Nadzor::prepoznajPocetak(uint32_t sadMs, time_t sad, float t, Odluka& odluka) {
  if (greskaSenzora(t)) {
    kandidatZaPredlog_ = uOpsegu_ = false;
    return;
  }
  if (t < donja_ - PRAG_ZAGREVANJA) {
    bioIspodPraga_ = true;
    kandidatZaPredlog_ = uOpsegu_ = false;
    if (!ispodPraga_) {
      ispodPraga_ = true;
      ispodPragaOd_ = sadMs;
    }
    if (ciklus_.predlozeno && sadMs - ispodPragaOd_ >= UGASEN_POSLE_PREDLOGA) {
      ciklus_.predlozeno = false;  // ugašen: sledeće paljenje dobija novi predlog
      odluka.promena = true;
    }
    return;
  }
  ispodPraga_ = false;
  if (ciklus_.predlozeno) {
    pocniSam(sadMs, sad, t, odluka);
    return;
  }
  if (!bioIspodPraga_) return;
  if (!kandidatZaPredlog_) {
    kandidatZaPredlog_ = true;
    kandidatZaPredlogOd_ = sadMs;
  }
  if (sadMs - kandidatZaPredlogOd_ < POTVRDA) return;
  ciklus_.predlozeno = true;
  kandidatZaPredlog_ = false;
  odluka.promena = true;
  odluka.pitanja.push_back({"🌡 Izgleda da si upalio inkubator. Da počnem ciklus?", {dugmePocni()}});
}

// Predlog je poslat, a korisnik ćuti: posle SAM_POCINJE u opsegu ciklus počinje sam. Temperatura
// je već u opsegu, pa nema zagrevanja: aktivan ciklus, a dan 1 od ulaska u opseg.
// Bez tačnog vremena (dan ciklusa ne bi mogao da se broji) čeka NTP.
void Nadzor::pocniSam(uint32_t sadMs, time_t sad, float t, Odluka& odluka) {
  if (t < donja_ || t > gornja_) {
    uOpsegu_ = false;
    return;
  }
  if (!uOpsegu_) {
    uOpsegu_ = true;
    uOpseguOd_ = sadMs;
  }
  uint32_t proslo = sadMs - uOpseguOd_;
  if (proslo < SAM_POCINJE || !vremeJePoznato(sad)) return;
  pocni(Faza::AKTIVAN, sad - proslo / 1000);
  odluka.promena = true;
  odluka.pitanja.push_back(
      {"▶️ Ciklus je počeo sam: temperatura je u opsegu već " + trajanjeMinuta(proslo / 60000) +
           ", a nisi odgovorio.\nNadzor je aktivan" + danTekst(sad) +
           ". Ako ciklus nije počeo, završi ga.",
       {dugmeZavrsi()}});
}

// Kraj ciklusa po kalendaru: od DAN_PODSETNIKA podsetnik jednom dnevno (na početku dana
// ciklusa), a DAN_ZATVARANJA se ciklus zatvara sam. Bez tačnog vremena dan se ne zna.
void Nadzor::proveriDan(time_t sad, Odluka& odluka) {
  if (ciklus_.faza != Faza::AKTIVAN || !vremeJePoznato(sad) || sad < ciklus_.pocetak) return;
  int64_t dan = (sad - ciklus_.pocetak) / DAN + 1;
  if (dan >= DAN_ZATVARANJA) {
    zatvori();
    odluka.promena = true;
    odluka.poruke.push_back("⏹ Ciklus traje već " + std::to_string(dan) +
                            " dana, pa sam ga zatvorio.\n" + UZBUNE_ISKLJUCENE);
    return;
  }
  if (dan < DAN_PODSETNIKA || dan <= ciklus_.podsetnikDan) return;
  ciklus_.podsetnikDan = (uint8_t)dan;
  odluka.promena = true;
  odluka.pitanja.push_back({"📅 Dan " + std::to_string(dan) + " od " +
                                std::to_string(DANA_CIKLUSA) +
                                ": vreme je da se ciklus završi.\nAko ga ne završiš, zatvoriću ga "
                                "sam " + std::to_string(DAN_ZATVARANJA) + ". dana.",
                            {dugmeZavrsi()}});
}

Odluka Nadzor::merenje(uint32_t sadMs, time_t sad, float t) {
  Odluka odluka;
  proveriDan(sad, odluka);
  if (!ciklus_.traje()) {  // nema ciklusa: merimo i prepoznajemo početak, ali ne uzbunjujemo
    prepoznajPocetak(sadMs, sad, t, odluka);
    return odluka;
  }

  if (ciklus_.faza == Faza::ZAGREVANJE) proveriKrajZagrevanja(sadMs, sad, t, odluka);
  // Tokom zagrevanja hladno je očekivano: ni poruke ni lampice do roka. Rok se meri tačnim
  // vremenom od „Počni“, pa ga restart ne vraća na nulu. Posle roka hladno je obična uzbuna.
  bool hladnoJeOcekivano = ciklus_.faza == Faza::ZAGREVANJE &&
                           !(vremeJePoznato(sad) && sad - ciklus_.pocetak >= ROK_ZAGREVANJA);

  // Lampica reaguje odmah, bez potvrde i histereze
  odluka.uzbuna = greskaSenzora(t) || (t < donja_ && !hladnoJeOcekivano) || t > gornja_;

  Stanje s = trenutnoStanje(t);
  if (hladnoJeOcekivano && s == HLADNO) s = U_REDU;
  if (s != kandidat_) {
    kandidat_ = s;
    kandidatOd_ = sadMs;
  }

  if (kandidat_ != prijavljeno_ && sadMs - kandidatOd_ >= POTVRDA) {
    // Stanje se promenilo i potrajalo je dovoljno dugo
    if (kandidat_ == U_REDU) {
      odluka.poruke.push_back("🐣 Sve je opet u redu: " + broj(t) + " °C " + opseg() +
                              "\nUzbuna je trajala " + trajanjeMinuta((sadMs - pocetakUzbune_) / 60000) + ".");
      if (ciklus_.pitanoHladno) {  // sledeća hladnoća je nova priča: može opet da se pita
        ciklus_.pitanoHladno = false;
        odluka.promena = true;
      }
    } else {
      if (kandidat_ == HLADNO) hladnoOd_ = kandidatOd_;
      if (prijavljeno_ == U_REDU) pocetakUzbune_ = kandidatOd_;  // uzbuna tek počinje
      odluka.poruke.push_back(opisUzbune(kandidat_, sad, t));
      poslednjeUpozorenje_ = sadMs;
    }
    prijavljeno_ = kandidat_;
  } else if (prijavljeno_ != U_REDU && sadMs - poslednjeUpozorenje_ >= PONAVLJANJE) {
    // Uzbuna i dalje traje: podseti, ali ne češće od PONAVLJANJE
    odluka.poruke.push_back("⏰ Uzbuna traje već " + trajanjeMinuta((sadMs - pocetakUzbune_) / 60000) + "\n" +
                            opisUzbune(prijavljeno_, sad, t));
    poslednjeUpozorenje_ = sadMs;
  }
  pitajZaKraj(sadMs, odluka);
  return odluka;
}

// Aktivan ciklus, a hladno je HLADNO_PITAJ_SATI: možda je inkubator namerno ugašen. Jednom pitaj;
// uzbune se nastavljaju, a ciklus ostaje otvoren dok korisnik ne odgovori.
void Nadzor::pitajZaKraj(uint32_t sadMs, Odluka& odluka) {
  if (ciklus_.faza != Faza::AKTIVAN || prijavljeno_ != HLADNO || ciklus_.pitanoHladno ||
      sadMs - hladnoOd_ < HLADNO_PITAJ_SATI * SAT_MS)
    return;
  ciklus_.pitanoHladno = true;
  odluka.promena = true;
  odluka.pitanja.push_back({"❓ Inkubator je hladan već " + std::to_string(HLADNO_PITAJ_SATI) +
                                " h. Da li je ciklus završen?",
                            {dugmeZavrsi(), dugmeNeNastavi()}});
}
