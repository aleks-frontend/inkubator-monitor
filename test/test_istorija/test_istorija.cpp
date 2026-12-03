// Testovi istorije koja preživi restart. Rade na računaru: `pio test -e native -f test_istorija`.
// Fleš je ovde lažno skladište u memoriji; "restart" je nova Istorija nad istim skladištem.
#include <unity.h>
#include <cmath>
#include <map>
#include <vector>
#include "istorija.h"

// Fleš u memoriji: segment -> tačke
class LaznoSkladiste : public Skladiste {
 public:
  std::map<uint32_t, std::vector<int16_t>> fajlovi;
  bool pokvaren = false;  // upis ne uspeva (pun ili neispravan fleš)
  int brojUpisa = 0;

  std::vector<uint32_t> segmenti() override {
    std::vector<uint32_t> s;
    for (auto& f : fajlovi) s.push_back(f.first);
    return s;
  }
  size_t velicina(uint32_t seg) override {
    auto f = fajlovi.find(seg);
    return f == fajlovi.end() ? 0 : f->second.size();
  }
  size_t procitaj(uint32_t seg, size_t od, int16_t* tacke, size_t n) override {
    auto f = fajlovi.find(seg);
    if (f == fajlovi.end() || od >= f->second.size()) return 0;
    size_t k = std::min(n, f->second.size() - od);
    for (size_t i = 0; i < k; i++) tacke[i] = f->second[od + i];
    return k;
  }
  bool dopisi(uint32_t seg, const int16_t* tacke, size_t n) override {
    if (pokvaren) return false;
    brojUpisa++;
    auto& f = fajlovi[seg];
    f.insert(f.end(), tacke, tacke + n);
    return true;
  }
  void obrisi(uint32_t seg) override { fajlovi.erase(seg); }

  size_t ukupnoTacaka() {
    size_t n = 0;
    for (auto& f : fajlovi) n += f.second.size();
    return n;
  }
};

const uint32_t MIN_MS = 60000;
const time_t PODNE = 1796299200;  // 03.12.2026. 12:00:00 UTC, početak minuta
const time_t DAN = 24 * 3600;

// Pločica: millis() od paljenja i (posle NTP-a) pravo vreme
struct Plocica {
  Istorija& ist;
  uint32_t ms = 0;
  time_t vreme = 0;  // 0 = NTP još nije stigao

  // Jedan minut rada: tačka sa temperaturom t
  void minut(float t) {
    ms += MIN_MS;
    if (vreme) vreme += 60;
    ist.tacka(ms, vreme, t);
  }
  void minuta(int n, float t) { for (int i = 0; i < n; i++) minut(t); }
};

// Koliko prozor ima pravih tačaka (bez rupa)
int brojTacaka(const Prozor& p) {
  int n = 0;
  for (float v : p.t) if (!std::isnan(v)) n++;
  return n;
}

void setUp() {}
void tearDown() {}

void test_bez_ntp_tacke_ne_idu_na_fles_ali_se_vide_na_grafiku() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist};
  p.minuta(30, 20.5);

  TEST_ASSERT_EQUAL(0, fles.ukupnoTacaka());
  Prozor pr = ist.poslednje(1440);
  TEST_ASSERT_FALSE(pr.imaVreme);
  TEST_ASSERT_EQUAL(30, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(20.5, pr.t.back());
  TEST_ASSERT_EQUAL_UINT32(30 * MIN_MS, pr.ms);
}

void test_upis_ide_u_paketima_od_10_i_posle_restarta_se_gubi_najvise_paket() {
  LaznoSkladiste fles;
  {
    Istorija ist(fles);
    ist.ucitaj();
    Plocica p{ist, 0, PODNE};
    p.minuta(9, 20.0);
    TEST_ASSERT_EQUAL(0, fles.brojUpisa);   // još nije pun paket
    p.minut(20.0);
    TEST_ASSERT_EQUAL(1, fles.brojUpisa);
    p.minuta(15, 21.25);                    // 25 tačaka: 20 na flešu, 5 u RAM-u
    TEST_ASSERT_EQUAL(2, fles.brojUpisa);
    TEST_ASSERT_EQUAL(25, brojTacaka(ist.poslednje(1440)));
  }  // nestanak struje

  Istorija ist(fles);
  ist.ucitaj();
  Prozor pr = ist.poslednje(1440);
  TEST_ASSERT_TRUE(pr.imaVreme);
  TEST_ASSERT_EQUAL(20, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(20.0, pr.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(21.25, pr.t[19]);
  TEST_ASSERT_EQUAL_INT64(PODNE + 20 * 60, pr.vreme);  // 20. tačka je upisana u 12:20
}

void test_posle_nestanka_struje_grafik_nastavlja_a_vreme_bez_struje_je_rupa() {
  LaznoSkladiste fles;
  {
    Istorija ist(fles);
    ist.ucitaj();
    Plocica p{ist, 0, PODNE};
    p.minuta(60, 20.0);  // 12:01–13:00, sve na flešu
  }
  // Struje nema 5 h. Pločica se pali u 18:00, a NTP stiže tek u 4. minutu.
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist};
  p.minuta(3, 19.5);
  p.vreme = PODNE + 6 * 3600 + 3 * 60;  // 18:03
  p.minuta(7, 19.5);                    // NTP stigao, 18:04–18:10

  Prozor pr = ist.poslednje(1440);
  TEST_ASSERT_TRUE(pr.imaVreme);
  TEST_ASSERT_EQUAL_INT64(PODNE + 6 * 3600 + 10 * 60, pr.vreme);
  TEST_ASSERT_EQUAL(60 + 300 + 10, pr.t.size());     // 12:01 … 18:10, minut po minut
  TEST_ASSERT_EQUAL_FLOAT(20.0, pr.t[59]);           // 13:00, poslednja pre nestanka
  TEST_ASSERT_TRUE(std::isnan(pr.t[60]));            // 13:01: nema struje
  TEST_ASSERT_TRUE(std::isnan(pr.t[359]));           // 18:00: nema struje
  TEST_ASSERT_EQUAL_FLOAT(19.5, pr.t[360]);          // 18:01: prva posle paljenja
  TEST_ASSERT_EQUAL(70, brojTacaka(pr));

  // I posle još jednog restarta je sve na mestu
  Istorija posle(fles);
  posle.ucitaj();
  TEST_ASSERT_EQUAL(70, brojTacaka(posle.poslednje(1440)));
}

void test_zapis_je_kruzni_posle_25_dana_najstarije_tacke_nestaju() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist, 0, PODNE};
  p.minuta(30 * 24 * 60, 20.0);  // 30 dana bez prekida

  // Na flešu je bar 25 dana, a najviše 25 dana i dva segmenta (2 × ~34 h)
  const size_t DAN_MIN = 24 * 60;
  TEST_ASSERT_GREATER_OR_EQUAL(25 * DAN_MIN, fles.ukupnoTacaka());
  TEST_ASSERT_LESS_OR_EQUAL(25 * DAN_MIN + 2 * 2048, fles.ukupnoTacaka());
  TEST_ASSERT_LESS_OR_EQUAL(19, fles.fajlovi.size());  // 19 × 4 KB = 76 KB od 128 KB

  // Grafik za 30 dana počinje pre najviše ~26,5 dana, a poslednja tačka je sad
  Prozor pr = ist.poslednje(30 * DAN_MIN);
  TEST_ASSERT_GREATER_OR_EQUAL(25 * DAN_MIN, pr.t.size());
  TEST_ASSERT_LESS_OR_EQUAL(25 * DAN_MIN + 2048, pr.t.size());
  TEST_ASSERT_EQUAL_INT64(PODNE + 30 * DAN, pr.vreme);
}

void test_prazan_fles_pocinje_praznu_istoriju() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Prozor pr = ist.poslednje(1440);
  TEST_ASSERT_EQUAL(0, pr.t.size());
}

void test_neispravni_podaci_iz_buducnosti_ne_blokiraju_novu_istoriju() {
  LaznoSkladiste fles;
  const uint32_t sad = PODNE / 60 / 2048;
  fles.fajlovi[sad] = std::vector<int16_t>(5000, 1234);        // predugačak fajl
  fles.fajlovi[sad + 1000] = std::vector<int16_t>(5, 1234);    // ~3 godine u budućnosti
  {
    Istorija ist(fles);
    ist.ucitaj();
    Plocica p{ist, 0, PODNE};
    p.minuta(10, 20.0);
  }
  Istorija ist(fles);
  ist.ucitaj();
  Prozor pr = ist.poslednje(1440);
  TEST_ASSERT_EQUAL_INT64(PODNE + 10 * 60, pr.vreme);
  TEST_ASSERT_EQUAL(10, pr.t.size());
  for (float v : pr.t) TEST_ASSERT_EQUAL_FLOAT(20.0, v);
  TEST_ASSERT_EQUAL(0, fles.fajlovi.count(sad + 1000));
}

void test_dve_tacke_u_istom_minutu_idu_jedna_za_drugom() {
  // Sat pločice malo "šeta", pa dve uzastopne tačke mogu da padnu u isti minut
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  ist.tacka(60000, PODNE + 1, 20.0);     // 12:00:01
  ist.tacka(120000, PODNE + 59, 20.5);   // 12:00:59: isti minut
  ist.tacka(180000, PODNE + 121, 21.0);  // 12:02:01
  Prozor pr = ist.poslednje(1440);
  TEST_ASSERT_EQUAL(3, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(20.0, pr.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(20.5, pr.t[1]);
  TEST_ASSERT_EQUAL_FLOAT(21.0, pr.t[2]);
  TEST_ASSERT_EQUAL_INT64(PODNE + 120, pr.vreme);
}

// Do 24 h grafik ostaje minut po minut: 1440 tačaka je granica ispod koje se ništa ne sabira.
void test_do_24_h_ostaje_jedna_tacka_po_minutu() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist, 0, PODNE};
  p.minuta(100, 20.5);

  Prozor pr = ist.zaGrafik(0, 24 * 60);
  TEST_ASSERT_EQUAL(1, pr.korakMinuta);
  TEST_ASSERT_EQUAL(100, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(20.5, pr.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(20.5, pr.t[99]);
  TEST_ASSERT_EQUAL_INT64(PODNE + 100 * 60, pr.vreme);
  // Prozor i dalje počinje pre 24 h, iako je sačuvano samo 100 minuta
  TEST_ASSERT_EQUAL_INT64(PODNE + 100 * 60 - 1439 * 60, pr.od);
}

// Preko 24 h tačke se sabiraju po 10 min. Poslednji korak je još u RAM-u (nije pun paket),
// a prosek je samo od pravih merenja.
void test_preko_24_h_sabira_po_10_minuta() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist, 0, PODNE};
  p.minuta(1440, 19.0);
  p.minuta(9, 22.0);

  Prozor pr = ist.zaGrafik(0, 7 * 24 * 60);
  TEST_ASSERT_EQUAL(10, pr.korakMinuta);
  TEST_ASSERT_EQUAL(145, pr.t.size());
  TEST_ASSERT_LESS_OR_EQUAL(1440, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(19.0, pr.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(19.0, pr.t[143]);
  // Poslednji korak: jedan minut od 19,0 (već na flešu) i devet od 22,0 (još u RAM-u)
  TEST_ASSERT_EQUAL_FLOAT(21.7, pr.t[144]);
  TEST_ASSERT_EQUAL_INT64(PODNE + 1449 * 60, pr.vreme);
}

// Rupa, −127 i 85 ne smeju da uđu u prosek: 5 pravih merenja od 20,0 ostaju 20,0,
// a korak u kome nema nijednog merenja ostaje rupa.
void test_rupa_i_greska_senzora_ne_ulaze_u_prosek() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist, 0, PODNE};
  p.minuta(1430, 19.0);
  p.minuta(10, NAN);          // ceo korak bez merenja
  p.minuta(3, NAN);
  p.minut(-127.0);
  p.minut(85.0);
  p.minuta(5, 20.0);          // jedini pravi brojevi u poslednjem koraku

  Prozor pr = ist.zaGrafik(0, 1450);
  TEST_ASSERT_EQUAL(10, pr.korakMinuta);
  TEST_ASSERT_EQUAL(145, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(19.0, pr.t[142]);
  TEST_ASSERT_TRUE(std::isnan(pr.t[143]));
  TEST_ASSERT_EQUAL_FLOAT(20.0, pr.t[144]);
}

// 10 dana tačno staje u 1440 tačaka po 10 min. Jedan minut više prelazi na sat,
// i dalje ispod granice, kroz više segmenata fleša.
void test_duzi_period_ne_salje_vise_od_1440_tacaka() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist, 0, PODNE};
  p.minuta(14400, 20.0);

  Prozor pr = ist.zaGrafik(0, 14400);
  TEST_ASSERT_EQUAL(10, pr.korakMinuta);
  TEST_ASSERT_EQUAL(1440, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(20.0, pr.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(20.0, pr.t[1439]);

  p.minut(20.0);  // 14401. minut
  Prozor sat = ist.zaGrafik(0, 25 * 24 * 60);
  TEST_ASSERT_EQUAL(60, sat.korakMinuta);
  TEST_ASSERT_EQUAL(241, sat.t.size());
  TEST_ASSERT_LESS_OR_EQUAL(1440, sat.t.size());
  TEST_ASSERT_EQUAL_FLOAT(20.0, sat.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(20.0, sat.t.back());
}

// Kratka istorija u periodu od 7 dana ostaje minut po minut: nema šta da se sabira.
void test_kratka_istorija_u_dugom_periodu_ostaje_minut_po_minutu() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist, 0, PODNE};
  p.minuta(120, 20.25);

  Prozor pr = ist.zaGrafik(0, 7 * 24 * 60);
  TEST_ASSERT_EQUAL(1, pr.korakMinuta);
  TEST_ASSERT_EQUAL(120, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(20.25, pr.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(20.25, pr.t[119]);
}

// Ceo ciklus počinje od zadatog minuta: starije tačke ne ulaze, rupa u sredini ostaje rupa.
void test_grafik_od_pocetka_ciklusa_ne_vraca_starije_i_cuva_rupu() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist, 0, PODNE};
  p.minuta(30, 20.0);
  p.vreme += 10 * 60;  // 10 min bez struje
  p.ms += 10 * MIN_MS;
  p.minuta(20, 21.0);

  const uint32_t prvi = (uint32_t)(PODNE / 60) + 1;
  Prozor sve = ist.zaGrafik(0, 24 * 60);
  TEST_ASSERT_EQUAL(60, sve.t.size());          // 30 + rupa 10 + 20
  TEST_ASSERT_EQUAL_FLOAT(20.0, sve.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(20.0, sve.t[29]);
  TEST_ASSERT_TRUE(std::isnan(sve.t[30]));
  TEST_ASSERT_TRUE(std::isnan(sve.t[39]));
  TEST_ASSERT_EQUAL_FLOAT(21.0, sve.t[40]);

  // Od početka rupe: tačke pre ciklusa otpadaju, a vodeća rupa se ne crta
  Prozor odRupe = ist.zaGrafik(prvi + 30, 0);
  TEST_ASSERT_EQUAL(1, odRupe.korakMinuta);
  TEST_ASSERT_EQUAL(20, odRupe.t.size());
  TEST_ASSERT_EQUAL_FLOAT(21.0, odRupe.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(21.0, odRupe.t[19]);
  TEST_ASSERT_EQUAL_INT64(PODNE + 60 * 60, odRupe.vreme);
  TEST_ASSERT_EQUAL_INT64((time_t)(prvi + 30) * 60, odRupe.od);

  // Od minuta usred prvih tačaka: rupa u sredini prozora ostaje
  Prozor odSredine = ist.zaGrafik(prvi + 19, 0);  // 20. tačka (vrednost 20,0)
  TEST_ASSERT_EQUAL(41, odSredine.t.size());      // 11 od 20,0 + rupa 10 + 20 od 21,0
  TEST_ASSERT_EQUAL_FLOAT(20.0, odSredine.t[0]);
  TEST_ASSERT_EQUAL_FLOAT(20.0, odSredine.t[10]);
  TEST_ASSERT_TRUE(std::isnan(odSredine.t[11]));
  TEST_ASSERT_TRUE(std::isnan(odSredine.t[20]));
  TEST_ASSERT_EQUAL_FLOAT(21.0, odSredine.t[21]);
}

void test_neuspeo_upis_ne_zaustavlja_istoriju() {
  LaznoSkladiste fles;
  Istorija ist(fles);
  ist.ucitaj();
  Plocica p{ist, 0, PODNE};
  fles.pokvaren = true;
  p.minuta(10, 20.0);   // ovaj paket propada
  fles.pokvaren = false;
  p.minuta(10, 21.0);   // sledeći se upisuje

  Istorija posle(fles);
  posle.ucitaj();
  Prozor pr = posle.poslednje(1440);
  TEST_ASSERT_EQUAL(10, pr.t.size());
  TEST_ASSERT_EQUAL_FLOAT(21.0, pr.t[0]);
  TEST_ASSERT_EQUAL_INT64(PODNE + 20 * 60, pr.vreme);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_bez_ntp_tacke_ne_idu_na_fles_ali_se_vide_na_grafiku);
  RUN_TEST(test_upis_ide_u_paketima_od_10_i_posle_restarta_se_gubi_najvise_paket);
  RUN_TEST(test_posle_nestanka_struje_grafik_nastavlja_a_vreme_bez_struje_je_rupa);
  RUN_TEST(test_zapis_je_kruzni_posle_25_dana_najstarije_tacke_nestaju);
  RUN_TEST(test_prazan_fles_pocinje_praznu_istoriju);
  RUN_TEST(test_neispravni_podaci_iz_buducnosti_ne_blokiraju_novu_istoriju);
  RUN_TEST(test_dve_tacke_u_istom_minutu_idu_jedna_za_drugom);
  RUN_TEST(test_do_24_h_ostaje_jedna_tacka_po_minutu);
  RUN_TEST(test_preko_24_h_sabira_po_10_minuta);
  RUN_TEST(test_rupa_i_greska_senzora_ne_ulaze_u_prosek);
  RUN_TEST(test_duzi_period_ne_salje_vise_od_1440_tacaka);
  RUN_TEST(test_kratka_istorija_u_dugom_periodu_ostaje_minut_po_minutu);
  RUN_TEST(test_grafik_od_pocetka_ciklusa_ne_vraca_starije_i_cuva_rupu);
  RUN_TEST(test_neuspeo_upis_ne_zaustavlja_istoriju);
  return UNITY_END();
}
