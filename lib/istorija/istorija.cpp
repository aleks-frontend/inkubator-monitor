#include "istorija.h"

#include <cmath>
#include "vreme.h"

// −127 i 85 nisu temperature: senzor ih javi kad ne radi ili nije stigao da izmeri.
// U stotinkama, isto kao što ih `uStotinke` upiše ako ipak stignu u istoriju.
static bool pravoMerenje(int16_t v) {
  return v != RUPA && v != -12700 && v != 8500;
}

// Najsitniji korak (1, 10 ili 60 min) pri kom prozor ima najviše ~1440 tačaka.
static uint32_t korakZa(uint32_t minuta) {
  if (minuta <= Istorija::NAJVISE_NA_GRAFIKU) return 1;
  if (minuta <= Istorija::NAJVISE_NA_GRAFIKU * 10) return 10;
  return 60;
}

static const uint32_t DAN_MINUTA = 24 * 60;
static const size_t NAJVISE_BEZ_VREMENA = DAN_MINUTA;  // bez NTP-a pamtimo najviše 24 h
static const uint32_t N = Istorija::TACAKA_U_SEGMENTU;  // tačaka (minuta) u segmentu

int16_t uStotinke(float t) {
  if (std::isnan(t)) return RUPA;
  float s = std::round(t * 100.0f);
  if (s > INT16_MAX) return INT16_MAX;
  if (s < INT16_MIN + 1) return INT16_MIN + 1;  // INT16_MIN je RUPA
  return (int16_t)s;
}

float izStotinki(int16_t v) { return v == RUPA ? NAN : v / 100.0f; }

Istorija::Istorija(Skladiste& skladiste) : skladiste_(skladiste) {}

// Poslednji sačuvan minut je kraj najnovijeg segmenta koji nije prazan
void Istorija::ucitaj() {
  imaPoslednji_ = false;
  for (uint32_t s : skladiste_.segmenti()) {
    size_t n = skladiste_.velicina(s);
    if (n > N) n = N;  // duži fajl nije naš zapis: gledamo samo segment
    if (n == 0) continue;
    uint32_t kraj = s * N + (uint32_t)n - 1;
    if (!imaPoslednji_ || kraj > poslednjiSacuvan_) poslednjiSacuvan_ = kraj;
    imaPoslednji_ = true;
  }
}

uint32_t Istorija::poslednjiMinut() const {
  return paket_.empty() ? poslednjiSacuvan_ : pocetakPaketa_ + (uint32_t)paket_.size() - 1;
}

void Istorija::tacka(uint32_t sadMs, time_t sad, float prosek) {
  int16_t v = uStotinke(prosek);
  if (!vremeJePoznato(sad)) {
    if (bezVremena_.size() >= NAJVISE_BEZ_VREMENA) bezVremena_.erase(bezVremena_.begin());
    bezVremena_.push_back({sadMs, v});
    return;
  }
  // NTP je upravo stigao: tačke od paljenja dobijaju vreme unazad
  for (const BezVremena& b : bezVremena_) smesti((uint32_t)(vremeUnazad(sad, sadMs, b.ms) / 60), b.v);
  bezVremena_.clear();
  smesti((uint32_t)(sad / 60), v);
}

// Minuti idu samo napred. Sat pločice malo "šeta", pa tačka može da padne u isti minut kao
// prethodna: tada ide u sledeći. Ako je sat otišao malo unazad (NTP ga ispravio), tačke
// čekaju da ga stigne. Ako je sačuvano više od dan "u budućnosti", ti podaci su neispravni
// (npr. pogrešno vreme ranije) i brišu se, da ne blokiraju novu istoriju.
void Istorija::smesti(uint32_t minut, int16_t v) {
  if (imaPodataka() && minut <= poslednjiMinut()) {
    uint32_t unazad = poslednjiMinut() - minut;
    if (unazad <= 1) minut = poslednjiMinut() + 1;
    else if (unazad < DAN_MINUTA) return;
    else obrisiBuducnost(minut);
  }
  if (paket_.empty()) pocetakPaketa_ = minut;
  else if (minut != poslednjiMinut() + 1) {
    upisiPaket();
    pocetakPaketa_ = minut;
  }
  paket_.push_back(v);
  if (paket_.size() >= PAKET) upisiPaket();
}

// Upiši paket na fleš. Minuti između poslednje sačuvane tačke i paketa (pločica nije radila)
// postaju RUPA, da svaka tačka ostane na mestu svog minuta.
void Istorija::upisiPaket() {
  if (paket_.empty()) return;
  uint32_t minut = pocetakPaketa_;
  size_t i = 0;
  while (i < paket_.size()) {
    uint32_t seg = minut / N;
    size_t mesto = minut % N;
    size_t imaju = skladiste_.velicina(seg);
    if (imaju > mesto) {  // segment već ima nešto na ovom mestu: nije naš zapis, kreće iznova
      skladiste_.obrisi(seg);
      imaju = 0;
    }
    std::vector<int16_t> upis(mesto > imaju ? mesto - imaju : 0, RUPA);
    while (i < paket_.size() && minut / N == seg) {
      upis.push_back(paket_[i++]);
      minut++;
    }
    skladiste_.dopisi(seg, upis.data(), upis.size());
  }
  poslednjiSacuvan_ = minut - 1;
  imaPoslednji_ = true;
  paket_.clear();
  obrisiStare(poslednjiSacuvan_);
}

// Kružni zapis: segment ide kad mu je i poslednji minut stariji od CUVA_MINUTA
void Istorija::obrisiStare(uint32_t minut) {
  if (minut < CUVA_MINUTA) return;
  for (uint32_t s : skladiste_.segmenti()) {
    if (s * N + N - 1 < minut - CUVA_MINUTA) skladiste_.obrisi(s);
  }
}

// Obriši sve sačuvano od ovog minuta nadalje (i paket koji čeka)
void Istorija::obrisiBuducnost(uint32_t minut) {
  paket_.clear();
  for (uint32_t s : skladiste_.segmenti()) {
    if (s * N + skladiste_.velicina(s) > minut) skladiste_.obrisi(s);
  }
  ucitaj();
}

// Saberi istoriju u korake. Rupa i greška senzora ne ulaze u zbir: korak bez ijednog
// pravog merenja ostaje prazan, umesto da postane nula ili temperatura komšije.
Prozor Istorija::zaGrafik(uint32_t odMinuta, uint32_t minuta) {
  Prozor p;
  if (!bezVremena_.empty()) {
    size_t n = bezVremena_.size();
    if (minuta != 0 && minuta < n) n = minuta;
    for (size_t i = bezVremena_.size() - n; i < bezVremena_.size(); i++) {
      int16_t v = bezVremena_[i].v;
      p.t.push_back(pravoMerenje(v) ? izStotinki(v) : NAN);
    }
    p.korakMinuta = 1;
    p.ms = bezVremena_.back().ms;
    return p;
  }
  if (!imaPodataka() || (odMinuta == 0 && minuta == 0)) return p;

  uint32_t kraj = poslednjiMinut();
  uint32_t pocetak;
  if (odMinuta != 0) {
    if (odMinuta > kraj) return p;
    pocetak = odMinuta;
  } else {
    pocetak = kraj + 1 >= minuta ? kraj + 1 - minuta : 0;
  }
  // Početak prozora ostaje i kad se vodeće rupe ne crtaju, da siva zona nestanka
  // struje na početku perioda ima gde da stane.
  p.od = (time_t)pocetak * 60;

  // Svaki sačuvan minut u opsegu. Minut koga nema u segmentu (ni u paketu) se ne zove:
  // to je rupa, i u sabiranju ostaje prazna kanta.
  auto obidji = [&](uint32_t od, uint32_t doMin, auto&& fn) {
    for (uint32_t seg : skladiste_.segmenti()) {
      uint32_t segOd = seg * N;
      uint32_t segDo = segOd + N - 1;
      if (segDo < od || segOd > doMin) continue;
      uint32_t citajOd = segOd > od ? segOd : od;
      uint32_t citajDo = segDo < doMin ? segDo : doMin;
      size_t n = citajDo - citajOd + 1;
      size_t procitano = 0;
      while (procitano < n) {
        int16_t buf[128];
        size_t k = n - procitano < 128 ? n - procitano : 128;
        size_t got = skladiste_.procitaj(seg, (citajOd - segOd) + procitano, buf, k);
        if (got == 0) break;
        for (size_t i = 0; i < got; i++) fn(citajOd + (uint32_t)procitano + (uint32_t)i, buf[i]);
        procitano += got;
        if (got < k) break;
      }
    }
    for (size_t i = 0; i < paket_.size(); i++) {
      uint32_t m = pocetakPaketa_ + (uint32_t)i;
      if (m >= od && m <= doMin) fn(m, paket_[i]);
    }
  };

  // Rupe pre prvog pravog merenja ne crtamo, pa ni ne troše korak (kratka istorija
  // u dugom periodu ostaje minut po minut).
  uint32_t prvi = kraj + 1;
  obidji(pocetak, kraj, [&](uint32_t m, int16_t v) {
    if (pravoMerenje(v) && m < prvi) prvi = m;
  });
  if (prvi > kraj) return p;
  pocetak = prvi;

  uint32_t duzina = kraj - pocetak + 1;
  uint32_t korak = korakZa(duzina);
  uint32_t nKanti = (duzina + korak - 1) / korak;
  struct Kanta {
    int32_t zbir = 0;
    int n = 0;
  };
  std::vector<Kanta> kante(nKanti);
  obidji(pocetak, kraj, [&](uint32_t m, int16_t v) {
    if (m < pocetak || m > kraj || !pravoMerenje(v)) return;
    uint32_t indeks = nKanti - 1 - (kraj - m) / korak;
    kante[indeks].zbir += v;
    kante[indeks].n++;
  });

  p.korakMinuta = korak;
  for (const Kanta& k : kante) p.t.push_back(k.n ? k.zbir / (100.0f * k.n) : NAN);
  p.imaVreme = true;
  p.vreme = (time_t)kraj * 60;
  return p;
}

Prozor Istorija::poslednje(uint32_t minuta) {
  Prozor p;
  if (!bezVremena_.empty()) {
    size_t n = bezVremena_.size() < minuta ? bezVremena_.size() : minuta;
    for (size_t i = bezVremena_.size() - n; i < bezVremena_.size(); i++) {
      p.t.push_back(izStotinki(bezVremena_[i].v));
    }
    p.ms = bezVremena_.back().ms;
    return p;
  }
  if (!imaPodataka() || minuta == 0) return p;

  uint32_t kraj = poslednjiMinut();
  uint32_t pocetak = kraj + 1 >= minuta ? kraj + 1 - minuta : 0;
  std::vector<int16_t> t(kraj - pocetak + 1, RUPA);
  for (uint32_t seg = pocetak / N; seg <= kraj / N; seg++) {
    uint32_t od = seg * N > pocetak ? seg * N : pocetak;
    uint32_t doMinuta = seg * N + N - 1 < kraj ? seg * N + N - 1 : kraj;
    skladiste_.procitaj(seg, od - seg * N, &t[od - pocetak], doMinuta - od + 1);
  }
  for (size_t i = 0; i < paket_.size(); i++) {
    uint32_t m = pocetakPaketa_ + (uint32_t)i;
    if (m >= pocetak) t[m - pocetak] = paket_[i];
  }

  size_t prva = 0;  // rupe na početku ne crtamo
  while (prva < t.size() && t[prva] == RUPA) prva++;
  for (size_t i = prva; i < t.size(); i++) p.t.push_back(izStotinki(t[i]));
  p.imaVreme = true;
  p.vreme = (time_t)kraj * 60;
  return p;
}
