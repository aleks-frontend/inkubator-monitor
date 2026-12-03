// Testovi logike nadzora. Rade na računaru: `pio test -e native`.
// Niz događaja sa izmišljenim vremenom ulazi (paljenje, merenja, akcije korisnika),
// a proveravamo šta izlazi: poruke i dugmad, da li je uzbuna aktivna i stanje ciklusa.
#include <unity.h>
#include <string>
#include <vector>
#include "nadzor.h"

const uint32_t S = 1000;        // ms u sekundi
const uint32_t MIN = 60 * S;    // ms u minuti
const uint32_t SAT_MS = 60 * MIN;  // ms u satu
const time_t MINUT = 60;        // s u minuti (za tačno vreme, time_t)
const uint32_t KORAK = 2 * S;   // pločica meri na svake 2 s

const time_t T0 = 1796304605;   // 03.12.2026. 14:30:05 po Beogradu (tačno vreme sa interneta)
const time_t DAN = 24 * 60 * 60;
const time_t NEPOZNATO = 600;   // pre NTP-a sat pločice kreće od 1970.

// Tačno vreme koje odgovara trenutku ms (sat pločice od početka testa ide uz T0)
time_t u(uint32_t ms) { return T0 + ms / S; }

// Meri istu temperaturu od `od` do `do_` (uključujući oba kraja) na svake 2 s
// i vraća sve poruke koje su za to vreme poslate.
std::vector<std::string> meri(Nadzor& n, uint32_t od, uint32_t do_, float t) {
  std::vector<std::string> sve;
  for (uint32_t sad = od; sad <= do_; sad += KORAK) {
    Odluka o = n.merenje(sad, u(sad), t);
    sve.insert(sve.end(), o.poruke.begin(), o.poruke.end());
    for (const Odgovor& p : o.pitanja) sve.push_back(p.tekst);
  }
  return sve;
}

// Kao meri, ali vraća i dugmad: samo poruke sa dugmadima (pitanja, predlozi, podsetnici)
std::vector<Odgovor> pitanja(Nadzor& n, uint32_t od, uint32_t do_, float t) {
  std::vector<Odgovor> sva;
  for (uint32_t sad = od; sad <= do_; sad += KORAK) {
    Odluka o = n.merenje(sad, u(sad), t);
    sva.insert(sva.end(), o.pitanja.begin(), o.pitanja.end());
  }
  return sva;
}

// Nadzor sa aktivnim ciklusom (zagrevanje je gotovo, dan 1 počinje u T0): uzbune rade
Nadzor uCiklusu() {
  Nadzor n(19.0, 21.0);
  Ciklus c;
  c.faza = Faza::AKTIVAN;
  c.pocetak = T0;
  n.obnovi(c);
  return n;
}

// Nadzor u kome je korisnik upravo pritisnuo „Počni“ (u T0): inkubator se zagreva
Nadzor uZagrevanju() {
  Nadzor n(19.0, 21.0);
  n.akcija(Akcija::POCNI, T0);
  return n;
}

void setUp() {}
void tearDown() {}

void test_hladno_salje_poruku_tek_posle_30_s() {
  Nadzor n = uCiklusu();
  meri(n, 0, 10 * S, 20.0);

  // 18,5 od 12 s: 28 s kasnije (40 s) još ništa
  TEST_ASSERT_EQUAL(0, meri(n, 12 * S, 40 * S, 18.5).size());

  // 42 s: prošlo je 30 s
  Odluka o = n.merenje(42 * S, u(42 * S), 18.5);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🥶 Prehladno je: 18,5 °C (cilj 19–21 °C)\nPilićima je zima, proveri grejač!",
      o.poruke[0].c_str());
}

void test_toplo_salje_poruku_tek_posle_30_s() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL(0, meri(n, 0, 28 * S, 22.34).size());

  Odluka o = n.merenje(30 * S, u(30 * S), 22.34);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🔥 Prevruće je: 22,3 °C (cilj 19–21 °C)\nPilići se kuvaju, proveri grejač!",
      o.poruke[0].c_str());
}

void test_kratak_skok_ne_salje_poruku() {
  Nadzor n = uCiklusu();
  std::vector<std::string> poruke = meri(n, 0, 10 * S, 20.0);
  // Otvorili smo inkubator na 28 s
  for (const std::string& p : meri(n, 12 * S, 38 * S, 17.0)) poruke.push_back(p);
  for (const std::string& p : meri(n, 40 * S, 30 * MIN, 20.0)) poruke.push_back(p);
  TEST_ASSERT_EQUAL(0, poruke.size());
}

void test_lampica_reaguje_odmah_bez_potvrde() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_FALSE(n.merenje(0, u(0), 20.0).uzbuna);
  TEST_ASSERT_TRUE(n.merenje(2 * S, u(2 * S), 18.9).uzbuna);
  TEST_ASSERT_TRUE(n.merenje(4 * S, u(4 * S), 21.1).uzbuna);
  TEST_ASSERT_FALSE(n.merenje(6 * S, u(6 * S), 19.0).uzbuna);  // granice su u opsegu
  TEST_ASSERT_FALSE(n.merenje(8 * S, u(8 * S), 21.0).uzbuna);
}

void test_podsetnik_na_15_min_sa_trajanjem() {
  Nadzor n = uCiklusu();
  // Hladno od 0 s, poruka u 30 s; uzbuna se računa od 0 s
  TEST_ASSERT_EQUAL(1, meri(n, 0, 30 * S, 18.0).size());

  // Do 15 min posle prve poruke (15:30) nema ničeg novog
  TEST_ASSERT_EQUAL(0, meri(n, 32 * S, 15 * MIN + 28 * S, 18.0).size());

  Odluka o = n.merenje(15 * MIN + 30 * S, u(15 * MIN + 30 * S), 18.0);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "⏰ Uzbuna traje već 15 min\n"
      "🥶 Prehladno je: 18 °C (cilj 19–21 °C)\nPilićima je zima, proveri grejač!",
      o.poruke[0].c_str());

  // Sledeći podsetnik posle još 15 min, sa trajanjem u satima kad pređe 60 min
  std::vector<std::string> kasnije = meri(n, 15 * MIN + 32 * S, 75 * MIN + 30 * S, 18.0);
  TEST_ASSERT_EQUAL(4, kasnije.size());
  TEST_ASSERT_EQUAL(0, kasnije[3].find("⏰ Uzbuna traje već 1 h 15 min\n"));
}

void test_povratak_u_red_javlja_trajanje_uzbune() {
  Nadzor n = uCiklusu();
  meri(n, 0, 47 * MIN - 2 * S, 22.0);  // toplo od 0 s

  // Nazad u opsegu od 47 min; poruka tek posle 30 s
  TEST_ASSERT_EQUAL(0, meri(n, 47 * MIN, 47 * MIN + 28 * S, 20.5).size());
  Odluka o = n.merenje(47 * MIN + 30 * S, u(47 * MIN + 30 * S), 20.5);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🐣 Sve je opet u redu: 20,5 °C (cilj 19–21 °C)\nUzbuna je trajala 47 min.",
      o.poruke[0].c_str());

  // Posle toga tišina, bez podsetnika
  TEST_ASSERT_EQUAL(0, meri(n, 47 * MIN + 32 * S, 120 * MIN, 20.5).size());
}

void test_histereza_pri_povratku_u_opseg() {
  Nadzor n = uCiklusu();
  meri(n, 0, 30 * S, 21.5);  // poslata uzbuna „toplo“

  // 20,9 je u opsegu, ali ne 0,2 °C dublje: uzbuna ostaje, nema poruke „sve je u redu“
  std::vector<std::string> poruke = meri(n, 32 * S, 10 * MIN, 20.9);
  TEST_ASSERT_EQUAL(0, poruke.size());

  // 20,7 je dovoljno duboko u opsegu
  poruke = meri(n, 10 * MIN + 2 * S, 11 * MIN, 20.7);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("🐣 Sve je opet u redu"));
}

void test_histereza_i_za_hladno() {
  Nadzor n = uCiklusu();
  meri(n, 0, 30 * S, 18.5);  // poslata uzbuna „hladno“
  TEST_ASSERT_EQUAL(0, meri(n, 32 * S, 10 * MIN, 19.1).size());
  TEST_ASSERT_EQUAL(1, meri(n, 10 * MIN + 2 * S, 11 * MIN, 19.3).size());
}

void test_minus_127_je_greska_senzora() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_TRUE(Nadzor::greskaSenzora(-127.0));
  TEST_ASSERT_TRUE(n.merenje(0, u(0), -127.0).uzbuna);
  TEST_ASSERT_EQUAL(0, meri(n, 2 * S, 28 * S, -127.0).size());

  Odluka o = n.merenje(30 * S, u(30 * S), -127.0);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING("🙈 Senzor se ne javlja! Proveri žice termometra.", o.poruke[0].c_str());
}

void test_85_je_greska_senzora_a_ne_toplo() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_TRUE(Nadzor::greskaSenzora(85.0));
  TEST_ASSERT_FALSE(Nadzor::greskaSenzora(84.9));
  std::vector<std::string> poruke = meri(n, 0, 30 * S, 85.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL_STRING("🙈 Senzor se ne javlja! Proveri žice termometra.", poruke[0].c_str());
}

void test_greska_senzora_pa_povratak_u_red() {
  Nadzor n = uCiklusu();
  meri(n, 0, 5 * MIN, -127.0);
  std::vector<std::string> poruke = meri(n, 5 * MIN + 2 * S, 6 * MIN, 20.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🐣 Sve je opet u redu: 20 °C (cilj 19–21 °C)\nUzbuna je trajala 5 min.", poruke[0].c_str());
}

void test_podsetnik_za_gresku_senzora_nema_temperaturu() {
  Nadzor n = uCiklusu();
  std::vector<std::string> poruke = meri(n, 0, 15 * MIN + 30 * S, 85.0);
  TEST_ASSERT_EQUAL(2, poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "⏰ Uzbuna traje već 15 min\n🙈 Senzor se ne javlja! Proveri žice termometra.",
      poruke[1].c_str());
}

void test_vreme_prelazi_preko_nule() {
  // millis() se vrati na 0 posle ~49 dana; potvrda od 30 s i dalje važi
  Nadzor n = uCiklusu();
  // (tačno vreme ide posebno: ciklus je i dalje u prvom danu)
  uint32_t pocetak = UINT32_MAX - 10 * S;
  for (uint32_t i = 0; i < 14; i++) {
    TEST_ASSERT_EQUAL(0, n.merenje(pocetak + i * KORAK, T0 + i * 2, 18.0).poruke.size());  // do +26 s
  }
  TEST_ASSERT_EQUAL(1, n.merenje(pocetak + 30 * S, T0 + 30, 18.0).poruke.size());
}

void test_temperatura_u_poruci_zaokruzuje_polovinu_navise() {
  // Senzor meri u koracima od 0,0625 °C, pa su 21,25 i 18,75 česta merenja.
  // Arduino String(v, 1) zaokružuje polovinu naviše (21,25 -> 21,3), pa tako i poruke.
  Nadzor n = uCiklusu();
  std::vector<std::string> poruke = meri(n, 0, 30 * S, 21.25);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("🔥 Prevruće je: 21,3 °C"));

  Nadzor m = uCiklusu();
  poruke = meri(m, 0, 30 * S, 18.75);
  TEST_ASSERT_EQUAL(0, poruke[0].find("🥶 Prehladno je: 18,8 °C"));
}

// ---- Ciklus inkubacije ----

void test_bez_ciklusa_nema_uzbuna() {
  Nadzor n(19.0, 21.0);
  TEST_ASSERT_EQUAL(0, meri(n, 0, 20 * MIN, 15.0).size());   // hladno
  TEST_ASSERT_EQUAL(0, meri(n, 20 * MIN, 40 * MIN, -127.0).size());  // senzor ne radi
  TEST_ASSERT_FALSE(n.merenje(40 * MIN + 2 * S, u(40 * MIN + 2 * S), 15.0).uzbuna);  // lampica: sve mirno
}

void test_pocni_pokrece_zagrevanje() {
  Nadzor n(19.0, 21.0);
  Odgovor o = n.akcija(Akcija::POCNI, T0);
  TEST_ASSERT_TRUE(o.promena);
  TEST_ASSERT_EQUAL_STRING(
      "▶️ Ciklus je počeo, inkubator se zagreva.\n"
      "Javiću kad temperatura uđe u opseg (cilj 19–21 °C). "
      "Do tada ne javljam da je hladno, a ostale uzbune rade.",
      o.tekst.c_str());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::ZAGREVANJE);
  TEST_ASSERT_EQUAL_INT64(T0, n.ciklus().pocetak);
}

void test_ponovljeno_pocni_kaze_koji_je_dan() {
  Nadzor n = uCiklusu();
  Odgovor o = n.akcija(Akcija::POCNI, T0 + 4 * DAN + 3 * 3600);
  TEST_ASSERT_FALSE(o.promena);
  TEST_ASSERT_EQUAL_STRING("ℹ️ Ciklus već traje, dan 5 od 21.", o.tekst.c_str());
}

void test_dan_ciklusa_se_menja_svaka_24_h_od_pocetka() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL_STRING("ℹ️ Ciklus već traje, dan 1 od 21.",
                           n.akcija(Akcija::POCNI, T0 + DAN - 1).tekst.c_str());
  TEST_ASSERT_EQUAL_STRING("ℹ️ Ciklus već traje, dan 2 od 21.",
                           n.akcija(Akcija::POCNI, T0 + DAN).tekst.c_str());
  TEST_ASSERT_EQUAL_STRING("ℹ️ Ciklus već traje, dan 21 od 21.",
                           n.akcija(Akcija::POCNI, T0 + 21 * DAN - 1).tekst.c_str());
}

void test_zavrsi_zatvara_ciklus_i_gasi_uzbune() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL(1, meri(n, 0, 30 * S, 15.0).size());  // uzbuna „hladno“ traje

  Odgovor o = n.akcija(Akcija::ZAVRSI, T0 + 20 * DAN + 3600);
  TEST_ASSERT_TRUE(o.promena);
  TEST_ASSERT_EQUAL_STRING(
      "⏹ Ciklus je završen, dan 21 od 21.\n"
      "Uzbune su isključene, a merenje i grafik rade i dalje.",
      o.tekst.c_str());

  // Ni podsetnik, ni „sve je u redu“, a lampica je mirna
  TEST_ASSERT_EQUAL(0, meri(n, 32 * S, 60 * MIN, 15.0).size());
  TEST_ASSERT_FALSE(n.merenje(60 * MIN + 2 * S, u(60 * MIN + 2 * S), 15.0).uzbuna);
}

void test_novi_ciklus_ne_nasledjuje_staru_uzbunu() {
  Nadzor n = uCiklusu();
  meri(n, 0, 30 * S, 15.0);  // uzbuna „hladno“
  n.akcija(Akcija::ZAVRSI, T0 + DAN);
  n.akcija(Akcija::POCNI, T0 + 2 * DAN);
  // U opsegu je: samo kraj zagrevanja, bez poruke „sve je opet u redu“ za uzbunu iz prošlog ciklusa
  std::vector<std::string> poruke = meri(n, 32 * S, 10 * MIN, 20.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("✅ Temperatura je u opsegu"));
}

void test_zavrsi_bez_ciklusa_samo_objasni() {
  Nadzor n(19.0, 21.0);
  Odgovor o = n.akcija(Akcija::ZAVRSI, T0);
  TEST_ASSERT_FALSE(o.promena);
  TEST_ASSERT_EQUAL_STRING("ℹ️ Nema aktivnog ciklusa, nema šta da se završi.", o.tekst.c_str());
}

void test_ciklus_prezivi_restart() {
  Nadzor pre = uCiklusu();
  Ciklus sacuvano = pre.ciklus();  // ide u NVS

  Nadzor posle(19.0, 21.0);        // restart: novi nadzor
  posle.obnovi(sacuvano);
  TEST_ASSERT_EQUAL(1, meri(posle, 0, 30 * S, 15.0).size());  // uzbune rade
  TEST_ASSERT_EQUAL_STRING("ℹ️ Ciklus već traje, dan 5 od 21.",
                           posle.akcija(Akcija::POCNI, T0 + 4 * DAN).tekst.c_str());
}

void test_bez_ciklusa_posle_restarta_i_dalje_nema_ciklusa() {
  Nadzor pre = uCiklusu();
  pre.akcija(Akcija::ZAVRSI, T0 + DAN);

  Nadzor posle(19.0, 21.0);
  posle.obnovi(pre.ciklus());
  TEST_ASSERT_EQUAL(0, meri(posle, 0, 30 * S, 15.0).size());
}

void test_paljenje_bez_ciklusa_nudi_dugme_pocni() {
  Nadzor n(19.0, 21.0);
  Odgovor o = n.paljenje(T0, 20 * S, true, 0).poruka;
  TEST_ASSERT_EQUAL_STRING("🔌 Uključen sam. Nema aktivnog ciklusa. Da li počinjemo?",
                           o.tekst.c_str());
  TEST_ASSERT_EQUAL(1, o.dugmad.size());
  TEST_ASSERT_EQUAL_STRING("▶️ Počni ciklus", o.dugmad[0].tekst.c_str());

  // Pritisak na dugme počinje ciklus
  Akcija a;
  TEST_ASSERT_TRUE(akcijaIzPodatka(o.dugmad[0].podatak, a));
  TEST_ASSERT_TRUE(n.akcija(a, T0 + 60).promena);
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::ZAGREVANJE);
}

void test_paljenje_u_ciklusu_kaze_dan() {
  Nadzor n = uCiklusu();
  Odgovor o = n.paljenje(T0 + 4 * DAN, 20 * S, true, 0).poruka;
  TEST_ASSERT_EQUAL_STRING(
      "🔌 Uključen sam. Ciklus se nastavlja, dan 5 od 21.\nPratim temperaturu (cilj 19–21 °C).",
      o.tekst.c_str());
  TEST_ASSERT_EQUAL(0, o.dugmad.size());
}

void test_poruka_pri_restartu_razlikuje_se_od_ukljucenja() {
  Nadzor n(19.0, 21.0);
  TEST_ASSERT_EQUAL_STRING("🔄 Restartovao sam se. Nema aktivnog ciklusa. Da li počinjemo?",
                           n.paljenje(T0, 20 * S, false, 0).poruka.tekst.c_str());
}

void test_paljenje_u_ciklusu_bez_tacnog_vremena() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL_STRING(
      "🔌 Uključen sam. Ciklus se nastavlja.\nPratim temperaturu (cilj 19–21 °C).",
      n.paljenje(NEPOZNATO, 20 * S, true, 0).poruka.tekst.c_str());
}

void test_nepoznat_podatak_dugmeta_nije_akcija() {
  Akcija a;
  TEST_ASSERT_FALSE(akcijaIzPodatka("nesto", a));
}

void test_pocni_pre_tacnog_vremena_trazi_novi_pokusaj() {
  // Bez tačnog vremena ne bi mogao da se broji dan ciklusa, ni posle restarta
  Nadzor n(19.0, 21.0);
  Odgovor o = n.akcija(Akcija::POCNI, NEPOZNATO);
  TEST_ASSERT_FALSE(o.promena);
  TEST_ASSERT_EQUAL_STRING(
      "⏳ Još ne znam tačno vreme, pa ne mogu da brojim dane ciklusa. Pokušaj ponovo za minut.",
      o.tekst.c_str());
  TEST_ASSERT_EQUAL(1, o.dugmad.size());
  TEST_ASSERT_EQUAL_STRING("▶️ Počni ciklus", o.dugmad[0].tekst.c_str());
}

void test_bez_tacnog_vremena_poruke_su_bez_dana() {
  // Restart u ciklusu, a NTP još nije stigao: dan nije poznat, ali Završi radi
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL_STRING("ℹ️ Ciklus već traje.",
                           n.akcija(Akcija::POCNI, NEPOZNATO).tekst.c_str());
  Odgovor o = n.akcija(Akcija::ZAVRSI, NEPOZNATO);
  TEST_ASSERT_TRUE(o.promena);
  TEST_ASSERT_EQUAL_STRING(
      "⏹ Ciklus je završen.\nUzbune su isključene, a merenje i grafik rade i dalje.",
      o.tekst.c_str());
}

void test_status_u_ciklusu_nudi_zavrsi() {
  Nadzor n = uCiklusu();
  Odgovor o = n.status(T0 + 4 * DAN, 20.34);
  TEST_ASSERT_EQUAL_STRING(
      "📋 Ciklus aktivan, dan 5 od 21. Uzbune su uključene.\n"
      "🐥 20,3 °C, u opsegu (cilj 19–21 °C)",
      o.tekst.c_str());
  TEST_ASSERT_EQUAL(1, o.dugmad.size());
  TEST_ASSERT_EQUAL_STRING("⏹ Završi ciklus", o.dugmad[0].tekst.c_str());

  // Pritisak na dugme završava ciklus
  Akcija a;
  TEST_ASSERT_TRUE(akcijaIzPodatka(o.dugmad[0].podatak, a));
  TEST_ASSERT_TRUE(n.akcija(a, T0 + 4 * DAN).promena);
  TEST_ASSERT_EQUAL(0, meri(n, 0, 30 * S, 15.0).size());
}

void test_status_bez_ciklusa_nudi_pocni() {
  Nadzor n(19.0, 21.0);
  Odgovor o = n.status(T0, 15.0);
  TEST_ASSERT_EQUAL_STRING(
      "📋 Nema aktivnog ciklusa. Uzbune su isključene.\n"
      "🥶 15 °C, ispod opsega (cilj 19–21 °C)",
      o.tekst.c_str());
  TEST_ASSERT_EQUAL(1, o.dugmad.size());
  TEST_ASSERT_EQUAL_STRING("▶️ Počni ciklus", o.dugmad[0].tekst.c_str());
}

void test_temp_pokazuje_dan_ciklusa() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL_STRING("🔥 21,5 °C, iznad opsega (cilj 19–21 °C)\n📋 Ciklus aktivan, dan 5 od 21.",
                           n.temp(T0 + 4 * DAN, 21.5).c_str());
  Nadzor bez(19.0, 21.0);
  TEST_ASSERT_EQUAL_STRING("🙈 Senzor se ne javlja, ne znam temperaturu (cilj 19–21 °C).\n"
                           "📋 Nema aktivnog ciklusa.",
                           bez.temp(T0, -127.0).c_str());
}

// Kratak prikaz za web: tačno „Nema aktivnog ciklusa“, „Zagrevanje“ ili „Dan 7 od 21“.
// Trajanje zagrevanja i „Ciklus aktivan“ ostaju u /status i /temp.
void test_prikaz_kaze_nema_ciklusa_zagrevanje_ili_dan() {
  Nadzor bez(19.0, 21.0);
  TEST_ASSERT_EQUAL_STRING("Nema aktivnog ciklusa", bez.prikaz(T0).c_str());

  Nadzor z = uZagrevanju();
  TEST_ASSERT_EQUAL_STRING("Zagrevanje", z.prikaz(T0 + 2 * 3600 + 5 * MINUT).c_str());

  // Dan 1 počinje u T0, pa je 6 dana kasnije dan 7
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL_STRING("Dan 7 od 21", n.prikaz(T0 + 6 * DAN).c_str());
  TEST_ASSERT_EQUAL_STRING("Dan 1 od 21", n.prikaz(T0).c_str());
  TEST_ASSERT_EQUAL_STRING("Dan 21 od 21", n.prikaz(T0 + 21 * DAN - 1).c_str());
  // Bez tačnog vremena dan se ne izmišlja
  TEST_ASSERT_EQUAL_STRING("Ciklus aktivan", n.prikaz(NEPOZNATO).c_str());
}

// ---- Zagrevanje: od „Počni“ dok temperatura prvi put ne uđe u opseg ----

void test_posle_pocni_hladan_inkubator_ne_izaziva_uzbunu() {
  Nadzor n = uZagrevanju();
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::ZAGREVANJE);
  TEST_ASSERT_EQUAL(0, meri(n, 0, 3 * 60 * MIN, 15.0).size());  // 3 h hladno
  TEST_ASSERT_FALSE(n.merenje(3 * 60 * MIN + 2 * S, u(3 * 60 * MIN + 2 * S), 15.0).uzbuna);
}

// Grafik „ceo ciklus“ počinje od „Počni“. Dan 1 kasnije pomeri `pocetak`, ali ne i ovaj trenutak.
void test_vreme_pocni_ostaje_i_kad_dan_1_krene_kasnije() {
  Nadzor n = uZagrevanju();
  TEST_ASSERT_EQUAL_INT64(T0, n.ciklus().poceo);

  meri(n, 0, 30 * S, 19.5);
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
  TEST_ASSERT_EQUAL_INT64(u(30 * S), n.ciklus().pocetak);
  TEST_ASSERT_EQUAL_INT64(T0, n.ciklus().poceo);

  // Restart usred ciklusa i dalje zna kad je korisnik pritisnuo „Počni“
  Nadzor posle(19.0, 21.0);
  posle.obnovi(n.ciklus());
  TEST_ASSERT_EQUAL_INT64(T0, posle.ciklus().poceo);

  posle.akcija(Akcija::ZAVRSI, u(40 * S));
  TEST_ASSERT_EQUAL_INT64(0, posle.ciklus().poceo);
  TEST_ASSERT_TRUE(posle.ciklus().faza == Faza::NEMA_CIKLUSA);
}

void test_ulazak_u_opseg_posle_30_s_pokrece_aktivan_ciklus() {
  Nadzor n = uZagrevanju();
  const uint32_t H2 = 2 * 60 * MIN;
  meri(n, 0, H2 - 2 * S, 15.0);

  // U opsegu od 2 h; potvrda posle 30 s, kao za uzbune
  TEST_ASSERT_EQUAL(0, meri(n, H2, H2 + 28 * S, 19.5).size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::ZAGREVANJE);

  Odluka o = n.merenje(H2 + 30 * S, u(H2 + 30 * S), 19.5);
  TEST_ASSERT_TRUE(o.promena);  // pločica čuva novu fazu odmah
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING("✅ Temperatura je u opsegu, nadzor je aktivan, dan 1 od 21.",
                           o.poruke[0].c_str());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
  // Dan 1 počinje kad se zagrevanje završi
  TEST_ASSERT_EQUAL_INT64(u(H2 + 30 * S), n.ciklus().pocetak);

  // Od sada „hladno“ radi
  std::vector<std::string> poruke = meri(n, H2 + 32 * S, H2 + 62 * S, 15.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("🥶 Prehladno je"));
}

void test_kratak_ulazak_u_opseg_ne_zavrsava_zagrevanje() {
  Nadzor n = uZagrevanju();
  meri(n, 0, 10 * MIN, 18.0);
  TEST_ASSERT_EQUAL(0, meri(n, 10 * MIN + 2 * S, 10 * MIN + 20 * S, 19.2).size());
  TEST_ASSERT_EQUAL(0, meri(n, 10 * MIN + 22 * S, 20 * MIN, 18.9).size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::ZAGREVANJE);
}

void test_zagrevanje_duze_od_6_h_daje_uzbunu() {
  Nadzor n = uZagrevanju();
  const uint32_t H6 = 6 * 60 * MIN;
  TEST_ASSERT_EQUAL(0, meri(n, 0, H6 - 2 * S, 17.5).size());
  TEST_ASSERT_TRUE(n.merenje(H6, u(H6), 17.5).uzbuna);  // lampica: posle roka hladno je kvar

  // Poruka posle iste potvrde od 30 s kao i ostale uzbune
  TEST_ASSERT_EQUAL(0, meri(n, H6 + 2 * S, H6 + 28 * S, 17.5).size());
  Odluka o = n.merenje(H6 + 30 * S, u(H6 + 30 * S), 17.5);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "⏰ Inkubator se zagreva već 6 h, a temperatura je i dalje ispod opsega: "
      "17,5 °C (cilj 19–21 °C)\nProveri grejač!",
      o.poruke[0].c_str());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::ZAGREVANJE);

  // Uzbuna traje: podsetnik na 15 min, kao i za ostale uzbune
  std::vector<std::string> poruke = meri(n, H6 + 32 * S, H6 + 15 * MIN + 30 * S, 17.5);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("⏰ Uzbuna traje već 15 min\n⏰ Inkubator se zagreva već 6 h"));

  TEST_ASSERT_EQUAL(3, meri(n, H6 + 15 * MIN + 32 * S, H6 + 61 * MIN, 17.5).size());

  // Kad ipak uđe u opseg, nadzor postaje aktivan i uzbuna se završava
  poruke = meri(n, H6 + 61 * MIN + 2 * S, H6 + 62 * MIN, 19.5);
  TEST_ASSERT_EQUAL(2, poruke.size());
  TEST_ASSERT_EQUAL_STRING("✅ Temperatura je u opsegu, nadzor je aktivan, dan 1 od 21.",
                           poruke[0].c_str());
  TEST_ASSERT_EQUAL(0, poruke[1].find("🐣 Sve je opet u redu"));
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
}

void test_toplo_radi_tokom_zagrevanja() {
  Nadzor n = uZagrevanju();
  TEST_ASSERT_TRUE(n.merenje(0, u(0), 22.0).uzbuna);
  std::vector<std::string> poruke = meri(n, 2 * S, 30 * S, 22.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🔥 Prevruće je: 22 °C (cilj 19–21 °C)\nPilići se kuvaju, proveri grejač!",
      poruke[0].c_str());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::ZAGREVANJE);  // iznad opsega nije kraj zagrevanja
}

void test_greska_senzora_radi_tokom_zagrevanja() {
  Nadzor n = uZagrevanju();
  TEST_ASSERT_TRUE(n.merenje(0, u(0), -127.0).uzbuna);
  std::vector<std::string> poruke = meri(n, 2 * S, 30 * S, -127.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL_STRING("🙈 Senzor se ne javlja! Proveri žice termometra.", poruke[0].c_str());
}

void test_restart_tokom_zagrevanja_nastavlja_zagrevanje_i_rok() {
  Nadzor pre = uZagrevanju();
  Ciklus sacuvano = pre.ciklus();  // ide u NVS

  // Restart 5 h posle „Počni“: novi nadzor, millis() kreće od nule
  Nadzor posle(19.0, 21.0);
  posle.obnovi(sacuvano);
  const time_t H5 = 5 * 3600;
  auto meriPosle = [&](uint32_t od, uint32_t do_, float t) {
    std::vector<std::string> sve;
    for (uint32_t ms = od; ms <= do_; ms += KORAK) {
      Odluka o = posle.merenje(ms, T0 + H5 + ms / S, t);
      sve.insert(sve.end(), o.poruke.begin(), o.poruke.end());
    }
    return sve;
  };
  // Hladno ni posle restarta nije uzbuna, i nije preskočio u aktivan ciklus
  TEST_ASSERT_EQUAL(0, meriPosle(0, 60 * MIN - 2 * S, 15.0).size());
  TEST_ASSERT_TRUE(posle.ciklus().faza == Faza::ZAGREVANJE);
  // Rok ističe 6 h posle „Počni“, a ne 6 h posle restarta (poruka posle potvrde od 30 s)
  std::vector<std::string> poruke = meriPosle(60 * MIN, 60 * MIN + 30 * S, 15.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("⏰ Inkubator se zagreva već 6 h"));
}

void test_status_i_temp_pokazuju_zagrevanje() {
  Nadzor n = uZagrevanju();
  const time_t T = T0 + 2 * 3600 + 5 * MINUT;
  Odgovor o = n.status(T, 17.0);
  TEST_ASSERT_EQUAL_STRING(
      "📋 Zagrevanje, traje 2 h 5 min. Uzbune su uključene, osim „hladno“ "
      "dok temperatura ne uđe u opseg.\n"
      "🥶 17 °C, ispod opsega (cilj 19–21 °C)",
      o.tekst.c_str());
  TEST_ASSERT_EQUAL(1, o.dugmad.size());
  TEST_ASSERT_EQUAL_STRING("⏹ Završi ciklus", o.dugmad[0].tekst.c_str());

  TEST_ASSERT_EQUAL_STRING(
      "🥶 17 °C, ispod opsega (cilj 19–21 °C)\n📋 Zagrevanje, traje 2 h 5 min.",
      n.temp(T, 17.0).c_str());
  // Bez tačnog vremena (restart bez interneta) trajanje se ne zna
  TEST_ASSERT_EQUAL_STRING("🥶 17 °C, ispod opsega (cilj 19–21 °C)\n📋 Zagrevanje.",
                           n.temp(NEPOZNATO, 17.0).c_str());
}

void test_poruke_tokom_zagrevanja_ne_govore_dan() {
  // Dan 1 počinje tek kad se zagrevanje završi
  Nadzor n = uZagrevanju();
  const time_t T = T0 + 5 * 3600;
  Odgovor o = n.akcija(Akcija::POCNI, T);
  TEST_ASSERT_FALSE(o.promena);
  TEST_ASSERT_EQUAL_STRING("ℹ️ Ciklus već traje: zagrevanje, traje 5 h 0 min.", o.tekst.c_str());

  // Struja se vratila tokom zagrevanja: zagrevanje se nastavlja, uz ponudu da se završi
  Pozdrav p = n.paljenje(T + 20, 20 * S, true, T - 35 * MINUT);
  TEST_ASSERT_EQUAL_STRING(
      "🔌 Struja se vratila, nije je bilo 35 min. Zagrevanje se nastavlja, traje 5 h 0 min.\n"
      "Javiću kad temperatura uđe u opseg (cilj 19–21 °C).",
      p.poruka.tekst.c_str());
  TEST_ASSERT_EQUAL(2, p.poruka.dugmad.size());

  o = n.akcija(Akcija::NASTAVI, T + MINUT);
  TEST_ASSERT_FALSE(o.promena);
  TEST_ASSERT_EQUAL_STRING("👍 Zagrevanje se nastavlja.", o.tekst.c_str());

  o = n.akcija(Akcija::ZAVRSI, T + 2 * MINUT);
  TEST_ASSERT_TRUE(o.promena);
  TEST_ASSERT_EQUAL_STRING(
      "⏹ Ciklus je završen.\nUzbune su isključene, a merenje i grafik rade i dalje.",
      o.tekst.c_str());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);
}

void test_novo_zagrevanje_ima_svoj_rok_i_potvrdu() {
  // Prvo zagrevanje je prešlo rok pa je ciklus završen; novo zagrevanje u istom radu pločice
  Nadzor n = uZagrevanju();
  const uint32_t H6 = 6 * 60 * MIN;
  TEST_ASSERT_EQUAL(1, meri(n, 0, H6 + 30 * S, 15.0).size());
  meri(n, H6 + 32 * S, H6 + 50 * S, 19.5);  // kratko u opsegu, pa kraj ciklusa
  n.akcija(Akcija::ZAVRSI, u(H6 + 52 * S));
  n.akcija(Akcija::POCNI, u(H6 + 54 * S));

  // Kratak ulazak u opseg iz prošlog zagrevanja se ne računa
  TEST_ASSERT_EQUAL(0, meri(n, H6 + 56 * S, H6 + 60 * S, 19.5).size());
  meri(n, H6 + 62 * S, 2 * H6 + 54 * S, 15.0);
  std::vector<std::string> poruke = meri(n, 2 * H6 + 56 * S, 2 * H6 + 84 * S, 15.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("⏰ Inkubator se zagreva već 6 h"));
}

// ---- Nestanak struje: period kad pločica nije radila ----

void test_posle_nestanka_struje_poruka_ima_tacno_trajanje() {
  // Poslednji znak života u T0, upaljena 35 min kasnije, NTP stigao 20 s posle paljenja
  Nadzor n(19.0, 21.0);
  Pozdrav p = n.paljenje(T0 + 35 * MINUT + 20, 20 * S, true, T0);
  TEST_ASSERT_TRUE(p.imaPrekid);
  TEST_ASSERT_EQUAL_INT64(T0, p.prekid.od);
  TEST_ASSERT_EQUAL_INT64(T0 + 35 * MINUT, p.prekid.do_);
  TEST_ASSERT_TRUE(p.prekid.bezStruje);
  TEST_ASSERT_EQUAL_STRING(
      "🔌 Struja se vratila, nije je bilo 35 min. Nema aktivnog ciklusa. Da li počinjemo?",
      p.poruka.tekst.c_str());
}

void test_restart_koji_nije_zbog_napajanja_nije_bez_struje() {
  // Npr. pločica je visila 10 min pa se restartovala: period postoji, ali nije „bez struje“
  Nadzor n(19.0, 21.0);
  Pozdrav p = n.paljenje(T0 + 10 * MINUT + 20, 20 * S, false, T0);
  TEST_ASSERT_TRUE(p.imaPrekid);
  TEST_ASSERT_FALSE(p.prekid.bezStruje);
  TEST_ASSERT_EQUAL_STRING(
      "🔄 Restartovao sam se, nisam radio 10 min. Nema aktivnog ciklusa. Da li počinjemo?",
      p.poruka.tekst.c_str());
}

void test_kratak_razmak_nije_period() {
  // Upload ili softverski restart: znak života pre 50 s, pločica se upalila za par sekundi
  Nadzor n(19.0, 21.0);
  Pozdrav p = n.paljenje(T0 + 50 + 20, 20 * S, false, T0);
  TEST_ASSERT_FALSE(p.imaPrekid);
  TEST_ASSERT_EQUAL_STRING("🔄 Restartovao sam se. Nema aktivnog ciklusa. Da li počinjemo?",
                           p.poruka.tekst.c_str());
  // Ni kratko izvlačenje napajanja (do 2 min) nije period
  TEST_ASSERT_FALSE(n.paljenje(T0 + 2 * MINUT + 20, 20 * S, true, T0).imaPrekid);
}

void test_bez_tacnog_vremena_poruka_je_bez_trajanja() {
  // NTP nije stigao (nema interneta): ne zna se koliko je trajalo, poruka ipak ide
  Nadzor n(19.0, 21.0);
  Pozdrav p = n.paljenje(NEPOZNATO, 2 * MIN, true, T0);
  TEST_ASSERT_FALSE(p.imaPrekid);
  TEST_ASSERT_EQUAL_STRING("🔌 Struja se vratila. Nema aktivnog ciklusa. Da li počinjemo?",
                           p.poruka.tekst.c_str());
  // Ni sačuvani trenutak se ne zna (prvo paljenje): obična poruka
  TEST_ASSERT_EQUAL_STRING("🔌 Uključen sam. Nema aktivnog ciklusa. Da li počinjemo?",
                           n.paljenje(T0, 20 * S, true, 0).poruka.tekst.c_str());
}

void test_u_ciklusu_poruka_o_struji_nudi_zavrsi_i_nastavi() {
  // Korisnik je možda namerno ugasio inkubator na kraju ciklusa
  Nadzor n = uCiklusu();
  Pozdrav p = n.paljenje(T0 + 4 * DAN + 35 * MINUT + 20, 20 * S, true, T0 + 4 * DAN);
  TEST_ASSERT_EQUAL_STRING(
      "🔌 Struja se vratila, nije je bilo 35 min. Ciklus se nastavlja, dan 5 od 21.\n"
      "Pratim temperaturu (cilj 19–21 °C).",
      p.poruka.tekst.c_str());
  TEST_ASSERT_EQUAL(2, p.poruka.dugmad.size());
  TEST_ASSERT_EQUAL_STRING("⏹ Završi ciklus", p.poruka.dugmad[0].tekst.c_str());
  TEST_ASSERT_EQUAL_STRING("▶️ Nastavi", p.poruka.dugmad[1].tekst.c_str());

  // Nastavi ne menja ništa, samo potvrdi
  Akcija a;
  TEST_ASSERT_TRUE(akcijaIzPodatka(p.poruka.dugmad[1].podatak, a));
  Odgovor o = n.akcija(a, T0 + 4 * DAN + 36 * MINUT);
  TEST_ASSERT_FALSE(o.promena);
  TEST_ASSERT_EQUAL_STRING("👍 Ciklus se nastavlja, dan 5 od 21.", o.tekst.c_str());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
  TEST_ASSERT_EQUAL(1, meri(n, 0, 30 * S, 15.0).size());  // uzbune i dalje rade

  // Završi završava ciklus
  TEST_ASSERT_TRUE(akcijaIzPodatka(p.poruka.dugmad[0].podatak, a));
  TEST_ASSERT_TRUE(n.akcija(a, T0 + 4 * DAN + 37 * MINUT).promena);
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);
}

void test_u_ciklusu_i_bez_tacnog_vremena_poruka_o_struji_ima_dugmad() {
  Nadzor n = uCiklusu();
  Pozdrav p = n.paljenje(NEPOZNATO, 2 * MIN, true, T0);
  TEST_ASSERT_EQUAL_STRING(
      "🔌 Struja se vratila. Ciklus se nastavlja.\nPratim temperaturu (cilj 19–21 °C).",
      p.poruka.tekst.c_str());
  TEST_ASSERT_EQUAL(2, p.poruka.dugmad.size());
}

void test_restart_u_ciklusu_nema_dugmad() {
  // Restart nije gašenje: korisnik nije mogao namerno da završi ciklus
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL(0, n.paljenje(T0 + 35 * MINUT + 20, 20 * S, false, T0).poruka.dugmad.size());
}

void test_nastavi_bez_ciklusa_samo_objasni() {
  Nadzor n(19.0, 21.0);
  Odgovor o = n.akcija(Akcija::NASTAVI, T0);
  TEST_ASSERT_FALSE(o.promena);
  TEST_ASSERT_EQUAL_STRING("ℹ️ Nema aktivnog ciklusa.", o.tekst.c_str());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);
}

// ---- Automatsko prepoznavanje ciklusa i podsetnici ----
// Granice 19–21 °C: predlog počinje kad temperatura pređe 14 °C (5 °C ispod donje granice)

void test_zagrevanje_bez_ciklusa_daje_jedan_predlog() {
  Nadzor n(19.0, 21.0);
  TEST_ASSERT_EQUAL(0, meri(n, 0, 10 * MIN, 10.0).size());  // hladan, ugašen

  // Pređe prag: predlog posle potvrde od 30 s
  TEST_ASSERT_EQUAL(0, meri(n, 10 * MIN + 2 * S, 10 * MIN + 30 * S, 14.5).size());
  Odluka o = n.merenje(10 * MIN + 32 * S, u(10 * MIN + 32 * S), 14.5);
  TEST_ASSERT_TRUE(o.promena);  // oznaka „već predloženo“ se čuva odmah
  TEST_ASSERT_EQUAL(0, o.poruke.size());
  TEST_ASSERT_EQUAL(1, o.pitanja.size());
  TEST_ASSERT_EQUAL_STRING("🌡 Izgleda da si upalio inkubator. Da počnem ciklus?",
                           o.pitanja[0].tekst.c_str());
  TEST_ASSERT_EQUAL(1, o.pitanja[0].dugmad.size());
  TEST_ASSERT_EQUAL_STRING("▶️ Počni ciklus", o.pitanja[0].dugmad[0].tekst.c_str());
  TEST_ASSERT_TRUE(n.ciklus().predlozeno);
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);

  // Temperatura i dalje raste i koleba se oko praga: nema novog predloga
  TEST_ASSERT_EQUAL(0, meri(n, 10 * MIN + 34 * S, 20 * MIN, 17.0).size());
  TEST_ASSERT_EQUAL(0, meri(n, 20 * MIN + 2 * S, 21 * MIN, 13.0).size());
  TEST_ASSERT_EQUAL(0, meri(n, 21 * MIN + 2 * S, 22 * MIN, 15.0).size());
}

void test_predlog_se_ne_ponavlja_posle_restarta() {
  Nadzor pre(19.0, 21.0);
  meri(pre, 0, 10 * MIN, 10.0);
  TEST_ASSERT_EQUAL(1, meri(pre, 10 * MIN + 2 * S, 11 * MIN, 14.5).size());
  Ciklus sacuvano = pre.ciklus();  // ide u NVS

  // Restart dok se zagreva, pa još jednom dok je ispod praga (npr. struja je trepnula)
  Nadzor posle(19.0, 21.0);
  posle.obnovi(sacuvano);
  TEST_ASSERT_EQUAL(0, meri(posle, 0, 5 * MIN, 13.5).size());
  TEST_ASSERT_EQUAL(0, meri(posle, 5 * MIN + 2 * S, 30 * MIN, 16.0).size());
}

void test_izmedju_ciklusa_nema_poruka() {
  // Posle „Završi“ inkubator je još topao: to nije novo zagrevanje
  Nadzor n = uCiklusu();
  n.akcija(Akcija::ZAVRSI, T0 + 21 * DAN);
  TEST_ASSERT_EQUAL(0, meri(n, 0, 2 * SAT_MS, 20.0).size());
  // Hladi se, pa stoji hladan danima: tišina (i senzor u kvaru ne javlja ništa)
  TEST_ASSERT_EQUAL(0, meri(n, 2 * SAT_MS + 2 * S, 10 * SAT_MS, 12.0).size());
  TEST_ASSERT_EQUAL(0, meri(n, 10 * SAT_MS + 2 * S, 11 * SAT_MS, -127.0).size());
  TEST_ASSERT_EQUAL(0, meri(n, 11 * SAT_MS + 2 * S, 30 * SAT_MS, 12.0).size());
  TEST_ASSERT_FALSE(n.merenje(30 * SAT_MS + 2 * S, u(30 * SAT_MS + 2 * S), 12.0).uzbuna);

  // Novo zagrevanje opet daje predlog: oznaka iz prošlog puta ne važi za novi ciklus
  TEST_ASSERT_EQUAL(1, meri(n, 30 * SAT_MS + 4 * S, 30 * SAT_MS + MIN, 14.5).size());
}

void test_predlog_posle_zavrsenog_ciklusa_koji_je_poceo_predlogom() {
  Nadzor n(19.0, 21.0);
  meri(n, 0, MIN, 10.0);
  TEST_ASSERT_EQUAL(1, meri(n, MIN + 2 * S, 2 * MIN, 14.5).size());  // predlog
  n.akcija(Akcija::POCNI, u(2 * MIN));
  n.akcija(Akcija::ZAVRSI, u(3 * MIN));
  TEST_ASSERT_FALSE(n.ciklus().predlozeno);
  meri(n, 3 * MIN + 2 * S, 4 * MIN, 10.0);
  TEST_ASSERT_EQUAL(1, meri(n, 4 * MIN + 2 * S, 5 * MIN, 14.5).size());
}

// Nadzor kome je predlog poslat u 1:32 (hladan do 1 min, pa iznad praga), a korisnik ćuti
Nadzor posleNeodgovorenogPredloga() {
  Nadzor n(19.0, 21.0);
  meri(n, 0, MIN, 10.0);
  meri(n, MIN + 2 * S, 2 * MIN, 14.5);
  TEST_ASSERT_TRUE(n.ciklus().predlozeno);
  return n;
}

void test_posle_sat_u_opsegu_bez_odgovora_ciklus_pocinje_sam() {
  Nadzor n = posleNeodgovorenogPredloga();
  TEST_ASSERT_EQUAL(0, meri(n, 2 * MIN + 2 * S, 3 * SAT_MS, 17.0).size());  // zagreva se

  // U opsegu od 3 h: posle sat vremena ciklus počinje sam
  const uint32_t U = 3 * SAT_MS + 2 * S;
  TEST_ASSERT_EQUAL(0, meri(n, U, U + SAT_MS - 2 * S, 20.0).size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);
  Odluka o = n.merenje(U + SAT_MS, u(U + SAT_MS), 20.0);
  TEST_ASSERT_TRUE(o.promena);
  TEST_ASSERT_EQUAL(1, o.pitanja.size());
  TEST_ASSERT_EQUAL_STRING(
      "▶️ Ciklus je počeo sam: temperatura je u opsegu već 1 h 0 min, a nisi odgovorio.\n"
      "Nadzor je aktivan, dan 1 od 21. Ako ciklus nije počeo, završi ga.",
      o.pitanja[0].tekst.c_str());
  TEST_ASSERT_EQUAL(1, o.pitanja[0].dugmad.size());
  TEST_ASSERT_EQUAL_STRING("⏹ Završi ciklus", o.pitanja[0].dugmad[0].tekst.c_str());

  // Temperatura je već u opsegu: odmah aktivan ciklus, a dan 1 počinje kad je ušla u opseg
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
  TEST_ASSERT_EQUAL_INT64(u(U), n.ciklus().pocetak);
  TEST_ASSERT_EQUAL_INT64(u(U), n.ciklus().poceo);  // nema „Počni“: ciklus počinje kad je ušao u opseg
  TEST_ASSERT_FALSE(n.ciklus().predlozeno);
  std::vector<std::string> poruke = meri(n, U + SAT_MS + 2 * S, U + SAT_MS + 32 * S, 15.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("🥶 Prehladno je"));  // uzbune rade
}

void test_izlazak_iz_opsega_vraca_sat_na_nulu() {
  Nadzor n = posleNeodgovorenogPredloga();
  meri(n, 2 * MIN + 2 * S, 50 * MIN, 20.0);
  meri(n, 50 * MIN + 2 * S, 52 * MIN, 18.5);  // otvoren inkubator
  TEST_ASSERT_EQUAL(0, meri(n, 52 * MIN + 2 * S, 112 * MIN, 20.0).size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);
  TEST_ASSERT_EQUAL(1, meri(n, 112 * MIN + 2 * S, 113 * MIN, 20.0).size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
}

void test_ugasen_posle_predloga_pa_ponovo_upaljen_daje_novi_predlog() {
  // Predlog bez odgovora, pa je inkubator ugašen pre nego što je stigao do opsega
  Nadzor n = posleNeodgovorenogPredloga();
  meri(n, 2 * MIN + 2 * S, 30 * MIN, 17.0);
  bool sacuvaj = false;
  for (uint32_t ms = 30 * MIN + 2 * S; ms <= 2 * SAT_MS; ms += KORAK)
    sacuvaj = n.merenje(ms, u(ms), 11.0).promena || sacuvaj;
  TEST_ASSERT_TRUE(sacuvaj);  // ugašen više od sat vremena: oznaka se briše i čuva
  TEST_ASSERT_FALSE(n.ciklus().predlozeno);

  // Upaljen ponovo (danima kasnije): novi predlog
  std::vector<Odgovor> p = pitanja(n, 2 * SAT_MS + 2 * S, 2 * SAT_MS + MIN, 15.0);
  TEST_ASSERT_EQUAL(1, p.size());
  TEST_ASSERT_EQUAL_STRING("🌡 Izgleda da si upalio inkubator. Da počnem ciklus?", p[0].tekst.c_str());
}

void test_bez_predloga_ciklus_ne_pocinje_sam() {
  // Pločica upaljena uz već topao inkubator (nije videla zagrevanje), ili tek završen ciklus
  Nadzor n(19.0, 21.0);
  TEST_ASSERT_EQUAL(0, meri(n, 0, 5 * SAT_MS, 20.0).size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);

  Nadzor m = uCiklusu();
  m.akcija(Akcija::ZAVRSI, T0 + 21 * DAN);
  TEST_ASSERT_EQUAL(0, meri(m, 0, 5 * SAT_MS, 20.0).size());
  TEST_ASSERT_TRUE(m.ciklus().faza == Faza::NEMA_CIKLUSA);
}

void test_restart_izmedju_predloga_i_samostalnog_pocetka() {
  Nadzor pre = posleNeodgovorenogPredloga();
  meri(pre, 2 * MIN + 2 * S, 40 * MIN, 20.0);

  // Posle restarta nema novog predloga, a sat vremena u opsegu se meri od paljenja
  Nadzor posle(19.0, 21.0);
  posle.obnovi(pre.ciklus());
  TEST_ASSERT_EQUAL(0, meri(posle, 0, SAT_MS - 2 * S, 20.0).size());
  std::vector<std::string> poruke = meri(posle, SAT_MS, SAT_MS, 20.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("▶️ Ciklus je počeo sam"));
}

void test_samostalni_pocetak_ceka_tacno_vreme() {
  // Bez tačnog vremena ne bi mogao da se broji dan ciklusa
  Nadzor n = posleNeodgovorenogPredloga();
  for (uint32_t ms = 2 * MIN + 2 * S; ms <= 3 * SAT_MS; ms += KORAK)
    TEST_ASSERT_EQUAL(0, n.merenje(ms, NEPOZNATO, 20.0).pitanja.size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);
  TEST_ASSERT_EQUAL(1, n.merenje(3 * SAT_MS + 2 * S, u(3 * SAT_MS + 2 * S), 20.0).pitanja.size());
}

void test_hladno_3_h_u_ciklusu_pita_da_li_je_zavrsen() {
  Nadzor n = uCiklusu();
  // Hladno od 0 s: uzbuna u 30 s, pa podsetnici na 15 min (11 do 3 h), bez pitanja
  std::vector<std::string> poruke = meri(n, 0, 3 * SAT_MS - 2 * S, 15.0);
  TEST_ASSERT_EQUAL(12, poruke.size());
  for (const std::string& p : poruke) TEST_ASSERT_EQUAL(std::string::npos, p.find("završen"));

  Odluka o = n.merenje(3 * SAT_MS, u(3 * SAT_MS), 15.0);
  TEST_ASSERT_TRUE(o.promena);  // oznaka „već pitano“ se čuva odmah
  TEST_ASSERT_TRUE(o.uzbuna);
  TEST_ASSERT_EQUAL(1, o.pitanja.size());
  TEST_ASSERT_EQUAL_STRING("❓ Inkubator je hladan već 3 h. Da li je ciklus završen?",
                           o.pitanja[0].tekst.c_str());
  TEST_ASSERT_EQUAL(2, o.pitanja[0].dugmad.size());
  TEST_ASSERT_EQUAL_STRING("⏹ Završi ciklus", o.pitanja[0].dugmad[0].tekst.c_str());
  TEST_ASSERT_EQUAL_STRING("Ne, nastavi", o.pitanja[0].dugmad[1].tekst.c_str());
  Akcija a;
  TEST_ASSERT_TRUE(akcijaIzPodatka(o.pitanja[0].dugmad[1].podatak, a));
  TEST_ASSERT_TRUE(a == Akcija::NASTAVI);

  // Bez odgovora: uzbune se nastavljaju, pitanje se ne ponavlja, a ciklus ostaje otvoren
  poruke = meri(n, 3 * SAT_MS + 2 * S, 30 * SAT_MS, 15.0);
  TEST_ASSERT_EQUAL(108, poruke.size());
  for (const std::string& p : poruke) TEST_ASSERT_EQUAL(0, p.find("⏰ Uzbuna traje"));
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
}

void test_pitanje_o_hladnoci_se_ne_ponavlja_posle_restarta() {
  Nadzor pre = uCiklusu();
  meri(pre, 0, 3 * SAT_MS, 15.0);
  TEST_ASSERT_TRUE(pre.ciklus().pitanoHladno);

  Nadzor posle(19.0, 21.0);
  posle.obnovi(pre.ciklus());
  TEST_ASSERT_EQUAL(0, pitanja(posle, 0, 5 * SAT_MS, 15.0).size());
  TEST_ASSERT_TRUE(posle.ciklus().faza == Faza::AKTIVAN);
}

void test_nova_hladnoca_posle_povratka_u_red_pita_ponovo() {
  Nadzor n = uCiklusu();
  meri(n, 0, 3 * SAT_MS, 15.0);  // pitano
  // Vratio se u opseg („sve je u redu“): oznaka se briše i čuva
  bool sacuvaj = false;
  for (uint32_t ms = 3 * SAT_MS + 2 * S; ms <= 3 * SAT_MS + MIN; ms += KORAK)
    sacuvaj = n.merenje(ms, u(ms), 20.0).promena || sacuvaj;
  TEST_ASSERT_TRUE(sacuvaj);
  TEST_ASSERT_FALSE(n.ciklus().pitanoHladno);

  // Nova hladnoća od 3:01:02 (uzbuna tek posle 30 s, ali se hladnoća računa od početka)
  const uint32_t H = 3 * SAT_MS + MIN + 2 * S;
  TEST_ASSERT_EQUAL(0, pitanja(n, H, H + 3 * SAT_MS - 2 * S, 15.0).size());
  TEST_ASSERT_EQUAL(1, pitanja(n, H + 3 * SAT_MS, H + 3 * SAT_MS, 15.0).size());
}

void test_greska_senzora_i_zagrevanje_ne_pitaju_o_kraju() {
  Nadzor n = uCiklusu();
  TEST_ASSERT_EQUAL(0, pitanja(n, 0, 5 * SAT_MS, -127.0).size());
  // Zagrevanje je hladno po prirodi, i posle roka od 6 h to je uzbuna za grejač, a ne kraj
  Nadzor z = uZagrevanju();
  TEST_ASSERT_EQUAL(0, pitanja(z, 0, 12 * SAT_MS, 15.0).size());
}

// Jedno merenje u opsegu u tačno vreme `sad` (ciklus iz uCiklusu počinje u T0)
Odluka merenjeUOpsegu(Nadzor& n, uint32_t& ms, time_t sad) {
  ms += KORAK;
  return n.merenje(ms, sad, 20.0);
}

void test_od_21_dana_podsetnik_jednom_dnevno() {
  Nadzor n = uCiklusu();
  uint32_t ms = 0;
  TEST_ASSERT_EQUAL(0, merenjeUOpsegu(n, ms, T0 + 20 * DAN - 1).pitanja.size());  // dan 20

  Odluka o = merenjeUOpsegu(n, ms, T0 + 20 * DAN);  // dan 21 počinje
  TEST_ASSERT_TRUE(o.promena);
  TEST_ASSERT_EQUAL(1, o.pitanja.size());
  TEST_ASSERT_EQUAL_STRING(
      "📅 Dan 21 od 21: vreme je da se ciklus završi.\n"
      "Ako ga ne završiš, zatvoriću ga sam 25. dana.",
      o.pitanja[0].tekst.c_str());
  TEST_ASSERT_EQUAL(1, o.pitanja[0].dugmad.size());
  TEST_ASSERT_EQUAL_STRING("⏹ Završi ciklus", o.pitanja[0].dugmad[0].tekst.c_str());

  // Ostatak dana: ništa
  for (time_t t = T0 + 20 * DAN + 60; t < T0 + 21 * DAN; t += 600)
    TEST_ASSERT_EQUAL(0, merenjeUOpsegu(n, ms, t).pitanja.size());

  o = merenjeUOpsegu(n, ms, T0 + 21 * DAN);  // dan 22
  TEST_ASSERT_EQUAL(1, o.pitanja.size());
  TEST_ASSERT_EQUAL(0, o.pitanja[0].tekst.find("📅 Dan 22 od 21"));
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
}

void test_podsetnik_se_ne_ponavlja_posle_restarta() {
  Nadzor pre = uCiklusu();
  uint32_t ms = 0;
  TEST_ASSERT_EQUAL(1, merenjeUOpsegu(pre, ms, T0 + 21 * DAN + 3600).pitanja.size());  // dan 22

  Nadzor posle(19.0, 21.0);
  posle.obnovi(pre.ciklus());
  ms = 0;
  TEST_ASSERT_EQUAL(0, merenjeUOpsegu(posle, ms, T0 + 21 * DAN + 5 * 3600).pitanja.size());
  Odluka o = merenjeUOpsegu(posle, ms, T0 + 22 * DAN);  // dan 23: novi podsetnik
  TEST_ASSERT_EQUAL(1, o.pitanja.size());
  TEST_ASSERT_EQUAL(0, o.pitanja[0].tekst.find("📅 Dan 23 od 21"));
}

void test_25_dana_ciklus_se_zatvara_sam() {
  Nadzor n = uCiklusu();
  uint32_t ms = 0;
  merenjeUOpsegu(n, ms, T0 + 23 * DAN);  // dan 24: podsetnik
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);

  Odluka o = merenjeUOpsegu(n, ms, T0 + 24 * DAN);  // dan 25
  TEST_ASSERT_TRUE(o.promena);
  TEST_ASSERT_EQUAL(0, o.pitanja.size());  // ni podsetnik
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "⏹ Ciklus traje već 25 dana, pa sam ga zatvorio.\n"
      "Uzbune su isključene, a merenje i grafik rade i dalje.",
      o.poruke[0].c_str());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);

  // Posle zatvaranja: hladno je tišina, i nema predloga dok se ne vidi novo zagrevanje
  for (uint32_t i = 0; i < 1000; i++) {
    ms += KORAK;
    Odluka p = n.merenje(ms, T0 + 24 * DAN + i * 2, 20.0);
    TEST_ASSERT_EQUAL(0, p.poruke.size() + p.pitanja.size());
  }
}

void test_plocica_upaljena_posle_25_dana_odmah_zatvara_ciklus() {
  Nadzor n = uCiklusu();
  uint32_t ms = 0;
  // Pre NTP-a se dan ne zna: ništa
  TEST_ASSERT_EQUAL(0, merenjeUOpsegu(n, ms, NEPOZNATO).poruke.size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
  Odluka o = merenjeUOpsegu(n, ms, T0 + 30 * DAN);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL(0, o.pitanja.size());
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::NEMA_CIKLUSA);
}

void test_novi_ciklus_ima_svoje_podsetnike() {
  Nadzor n = uCiklusu();
  uint32_t ms = 0;
  merenjeUOpsegu(n, ms, T0 + 22 * DAN);  // podsetnik za dan 23
  n.akcija(Akcija::ZAVRSI, T0 + 22 * DAN + 60);
  TEST_ASSERT_EQUAL(0, n.ciklus().podsetnikDan);

  // Novi ciklus: „Počni“, pa zagrevanje se završi posle 30 s u opsegu
  const time_t T1 = T0 + 23 * DAN;
  n.akcija(Akcija::POCNI, T1);
  for (time_t t = T1; t <= T1 + 32; t += 2) merenjeUOpsegu(n, ms, t);
  TEST_ASSERT_TRUE(n.ciklus().faza == Faza::AKTIVAN);
  TEST_ASSERT_EQUAL(0, merenjeUOpsegu(n, ms, T1 + 19 * DAN).pitanja.size());          // dan 20
  TEST_ASSERT_EQUAL(1, merenjeUOpsegu(n, ms, T1 + 20 * DAN + 60).pitanja.size());     // dan 21
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_hladno_salje_poruku_tek_posle_30_s);
  RUN_TEST(test_toplo_salje_poruku_tek_posle_30_s);
  RUN_TEST(test_kratak_skok_ne_salje_poruku);
  RUN_TEST(test_lampica_reaguje_odmah_bez_potvrde);
  RUN_TEST(test_podsetnik_na_15_min_sa_trajanjem);
  RUN_TEST(test_povratak_u_red_javlja_trajanje_uzbune);
  RUN_TEST(test_histereza_pri_povratku_u_opseg);
  RUN_TEST(test_histereza_i_za_hladno);
  RUN_TEST(test_minus_127_je_greska_senzora);
  RUN_TEST(test_85_je_greska_senzora_a_ne_toplo);
  RUN_TEST(test_greska_senzora_pa_povratak_u_red);
  RUN_TEST(test_podsetnik_za_gresku_senzora_nema_temperaturu);
  RUN_TEST(test_vreme_prelazi_preko_nule);
  RUN_TEST(test_temperatura_u_poruci_zaokruzuje_polovinu_navise);
  RUN_TEST(test_bez_ciklusa_nema_uzbuna);
  RUN_TEST(test_pocni_pokrece_zagrevanje);
  RUN_TEST(test_ponovljeno_pocni_kaze_koji_je_dan);
  RUN_TEST(test_dan_ciklusa_se_menja_svaka_24_h_od_pocetka);
  RUN_TEST(test_zavrsi_zatvara_ciklus_i_gasi_uzbune);
  RUN_TEST(test_novi_ciklus_ne_nasledjuje_staru_uzbunu);
  RUN_TEST(test_zavrsi_bez_ciklusa_samo_objasni);
  RUN_TEST(test_ciklus_prezivi_restart);
  RUN_TEST(test_bez_ciklusa_posle_restarta_i_dalje_nema_ciklusa);
  RUN_TEST(test_paljenje_bez_ciklusa_nudi_dugme_pocni);
  RUN_TEST(test_paljenje_u_ciklusu_kaze_dan);
  RUN_TEST(test_poruka_pri_restartu_razlikuje_se_od_ukljucenja);
  RUN_TEST(test_paljenje_u_ciklusu_bez_tacnog_vremena);
  RUN_TEST(test_nepoznat_podatak_dugmeta_nije_akcija);
  RUN_TEST(test_pocni_pre_tacnog_vremena_trazi_novi_pokusaj);
  RUN_TEST(test_bez_tacnog_vremena_poruke_su_bez_dana);
  RUN_TEST(test_status_u_ciklusu_nudi_zavrsi);
  RUN_TEST(test_status_bez_ciklusa_nudi_pocni);
  RUN_TEST(test_temp_pokazuje_dan_ciklusa);
  RUN_TEST(test_prikaz_kaze_nema_ciklusa_zagrevanje_ili_dan);
  RUN_TEST(test_posle_pocni_hladan_inkubator_ne_izaziva_uzbunu);
  RUN_TEST(test_vreme_pocni_ostaje_i_kad_dan_1_krene_kasnije);
  RUN_TEST(test_ulazak_u_opseg_posle_30_s_pokrece_aktivan_ciklus);
  RUN_TEST(test_kratak_ulazak_u_opseg_ne_zavrsava_zagrevanje);
  RUN_TEST(test_zagrevanje_duze_od_6_h_daje_uzbunu);
  RUN_TEST(test_toplo_radi_tokom_zagrevanja);
  RUN_TEST(test_greska_senzora_radi_tokom_zagrevanja);
  RUN_TEST(test_restart_tokom_zagrevanja_nastavlja_zagrevanje_i_rok);
  RUN_TEST(test_status_i_temp_pokazuju_zagrevanje);
  RUN_TEST(test_poruke_tokom_zagrevanja_ne_govore_dan);
  RUN_TEST(test_novo_zagrevanje_ima_svoj_rok_i_potvrdu);
  RUN_TEST(test_posle_nestanka_struje_poruka_ima_tacno_trajanje);
  RUN_TEST(test_restart_koji_nije_zbog_napajanja_nije_bez_struje);
  RUN_TEST(test_kratak_razmak_nije_period);
  RUN_TEST(test_bez_tacnog_vremena_poruka_je_bez_trajanja);
  RUN_TEST(test_u_ciklusu_poruka_o_struji_nudi_zavrsi_i_nastavi);
  RUN_TEST(test_u_ciklusu_i_bez_tacnog_vremena_poruka_o_struji_ima_dugmad);
  RUN_TEST(test_restart_u_ciklusu_nema_dugmad);
  RUN_TEST(test_nastavi_bez_ciklusa_samo_objasni);
  RUN_TEST(test_zagrevanje_bez_ciklusa_daje_jedan_predlog);
  RUN_TEST(test_predlog_se_ne_ponavlja_posle_restarta);
  RUN_TEST(test_izmedju_ciklusa_nema_poruka);
  RUN_TEST(test_predlog_posle_zavrsenog_ciklusa_koji_je_poceo_predlogom);
  RUN_TEST(test_posle_sat_u_opsegu_bez_odgovora_ciklus_pocinje_sam);
  RUN_TEST(test_izlazak_iz_opsega_vraca_sat_na_nulu);
  RUN_TEST(test_ugasen_posle_predloga_pa_ponovo_upaljen_daje_novi_predlog);
  RUN_TEST(test_bez_predloga_ciklus_ne_pocinje_sam);
  RUN_TEST(test_restart_izmedju_predloga_i_samostalnog_pocetka);
  RUN_TEST(test_samostalni_pocetak_ceka_tacno_vreme);
  RUN_TEST(test_hladno_3_h_u_ciklusu_pita_da_li_je_zavrsen);
  RUN_TEST(test_pitanje_o_hladnoci_se_ne_ponavlja_posle_restarta);
  RUN_TEST(test_nova_hladnoca_posle_povratka_u_red_pita_ponovo);
  RUN_TEST(test_greska_senzora_i_zagrevanje_ne_pitaju_o_kraju);
  RUN_TEST(test_od_21_dana_podsetnik_jednom_dnevno);
  RUN_TEST(test_podsetnik_se_ne_ponavlja_posle_restarta);
  RUN_TEST(test_25_dana_ciklus_se_zatvara_sam);
  RUN_TEST(test_plocica_upaljena_posle_25_dana_odmah_zatvara_ciklus);
  RUN_TEST(test_novi_ciklus_ima_svoje_podsetnike);
  return UNITY_END();
}
