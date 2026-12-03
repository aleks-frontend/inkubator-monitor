// Testovi logike nadzora. Rade na računaru: `pio test -e native`.
// Niz merenja sa izmišljenim vremenom ulazi, a proveravamo koje poruke izlaze i da li je uzbuna aktivna.
#include <unity.h>
#include <string>
#include <vector>
#include "nadzor.h"

const uint32_t S = 1000;        // ms u sekundi
const uint32_t MIN = 60 * S;    // ms u minuti
const uint32_t KORAK = 2 * S;   // pločica meri na svake 2 s

// Meri istu temperaturu od `od` do `do_` (uključujući oba kraja) na svake 2 s
// i vraća sve poruke koje su za to vreme poslate.
std::vector<std::string> meri(Nadzor& n, uint32_t od, uint32_t do_, float t) {
  std::vector<std::string> sve;
  for (uint32_t sad = od; sad <= do_; sad += KORAK) {
    Odluka o = n.merenje(sad, t);
    sve.insert(sve.end(), o.poruke.begin(), o.poruke.end());
  }
  return sve;
}

void setUp() {}
void tearDown() {}

void test_hladno_salje_poruku_tek_posle_30_s() {
  Nadzor n(19.0, 21.0);
  meri(n, 0, 10 * S, 20.0);

  // 18,5 od 12 s: 28 s kasnije (40 s) još ništa
  TEST_ASSERT_EQUAL(0, meri(n, 12 * S, 40 * S, 18.5).size());

  // 42 s: prošlo je 30 s
  Odluka o = n.merenje(42 * S, 18.5);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🥶 Prehladno je: 18,5 °C (cilj 19–21 °C)\nPilićima je zima, proveri grejač!",
      o.poruke[0].c_str());
}

void test_toplo_salje_poruku_tek_posle_30_s() {
  Nadzor n(19.0, 21.0);
  TEST_ASSERT_EQUAL(0, meri(n, 0, 28 * S, 22.34).size());

  Odluka o = n.merenje(30 * S, 22.34);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🔥 Prevruće je: 22,3 °C (cilj 19–21 °C)\nPilići se kuvaju, proveri grejač!",
      o.poruke[0].c_str());
}

void test_kratak_skok_ne_salje_poruku() {
  Nadzor n(19.0, 21.0);
  std::vector<std::string> poruke = meri(n, 0, 10 * S, 20.0);
  // Otvorili smo inkubator na 28 s
  for (const std::string& p : meri(n, 12 * S, 38 * S, 17.0)) poruke.push_back(p);
  for (const std::string& p : meri(n, 40 * S, 30 * MIN, 20.0)) poruke.push_back(p);
  TEST_ASSERT_EQUAL(0, poruke.size());
}

void test_lampica_reaguje_odmah_bez_potvrde() {
  Nadzor n(19.0, 21.0);
  TEST_ASSERT_FALSE(n.merenje(0, 20.0).uzbuna);
  TEST_ASSERT_TRUE(n.merenje(2 * S, 18.9).uzbuna);
  TEST_ASSERT_TRUE(n.merenje(4 * S, 21.1).uzbuna);
  TEST_ASSERT_FALSE(n.merenje(6 * S, 19.0).uzbuna);  // granice su u opsegu
  TEST_ASSERT_FALSE(n.merenje(8 * S, 21.0).uzbuna);
}

void test_podsetnik_na_15_min_sa_trajanjem() {
  Nadzor n(19.0, 21.0);
  // Hladno od 0 s, poruka u 30 s; uzbuna se računa od 0 s
  TEST_ASSERT_EQUAL(1, meri(n, 0, 30 * S, 18.0).size());

  // Do 15 min posle prve poruke (15:30) nema ničeg novog
  TEST_ASSERT_EQUAL(0, meri(n, 32 * S, 15 * MIN + 28 * S, 18.0).size());

  Odluka o = n.merenje(15 * MIN + 30 * S, 18.0);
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
  Nadzor n(19.0, 21.0);
  meri(n, 0, 47 * MIN - 2 * S, 22.0);  // toplo od 0 s

  // Nazad u opsegu od 47 min; poruka tek posle 30 s
  TEST_ASSERT_EQUAL(0, meri(n, 47 * MIN, 47 * MIN + 28 * S, 20.5).size());
  Odluka o = n.merenje(47 * MIN + 30 * S, 20.5);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🐣 Sve je opet u redu: 20,5 °C (cilj 19–21 °C)\nUzbuna je trajala 47 min.",
      o.poruke[0].c_str());

  // Posle toga tišina, bez podsetnika
  TEST_ASSERT_EQUAL(0, meri(n, 47 * MIN + 32 * S, 120 * MIN, 20.5).size());
}

void test_histereza_pri_povratku_u_opseg() {
  Nadzor n(19.0, 21.0);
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
  Nadzor n(19.0, 21.0);
  meri(n, 0, 30 * S, 18.5);  // poslata uzbuna „hladno“
  TEST_ASSERT_EQUAL(0, meri(n, 32 * S, 10 * MIN, 19.1).size());
  TEST_ASSERT_EQUAL(1, meri(n, 10 * MIN + 2 * S, 11 * MIN, 19.3).size());
}

void test_minus_127_je_greska_senzora() {
  Nadzor n(19.0, 21.0);
  TEST_ASSERT_TRUE(Nadzor::greskaSenzora(-127.0));
  TEST_ASSERT_TRUE(n.merenje(0, -127.0).uzbuna);
  TEST_ASSERT_EQUAL(0, meri(n, 2 * S, 28 * S, -127.0).size());

  Odluka o = n.merenje(30 * S, -127.0);
  TEST_ASSERT_EQUAL(1, o.poruke.size());
  TEST_ASSERT_EQUAL_STRING("🙈 Senzor se ne javlja! Proveri žice termometra.", o.poruke[0].c_str());
}

void test_85_je_greska_senzora_a_ne_toplo() {
  Nadzor n(19.0, 21.0);
  TEST_ASSERT_TRUE(Nadzor::greskaSenzora(85.0));
  TEST_ASSERT_FALSE(Nadzor::greskaSenzora(84.9));
  std::vector<std::string> poruke = meri(n, 0, 30 * S, 85.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL_STRING("🙈 Senzor se ne javlja! Proveri žice termometra.", poruke[0].c_str());
}

void test_greska_senzora_pa_povratak_u_red() {
  Nadzor n(19.0, 21.0);
  meri(n, 0, 5 * MIN, -127.0);
  std::vector<std::string> poruke = meri(n, 5 * MIN + 2 * S, 6 * MIN, 20.0);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "🐣 Sve je opet u redu: 20 °C (cilj 19–21 °C)\nUzbuna je trajala 5 min.", poruke[0].c_str());
}

void test_podsetnik_za_gresku_senzora_nema_temperaturu() {
  Nadzor n(19.0, 21.0);
  std::vector<std::string> poruke = meri(n, 0, 15 * MIN + 30 * S, 85.0);
  TEST_ASSERT_EQUAL(2, poruke.size());
  TEST_ASSERT_EQUAL_STRING(
      "⏰ Uzbuna traje već 15 min\n🙈 Senzor se ne javlja! Proveri žice termometra.",
      poruke[1].c_str());
}

void test_vreme_prelazi_preko_nule() {
  // millis() se vrati na 0 posle ~49 dana; potvrda od 30 s i dalje važi
  Nadzor n(19.0, 21.0);
  uint32_t pocetak = UINT32_MAX - 10 * S;
  for (uint32_t i = 0; i < 14; i++) {
    TEST_ASSERT_EQUAL(0, n.merenje(pocetak + i * KORAK, 18.0).poruke.size());  // do +26 s
  }
  TEST_ASSERT_EQUAL(1, n.merenje(pocetak + 30 * S, 18.0).poruke.size());
}

void test_temperatura_u_poruci_zaokruzuje_polovinu_navise() {
  // Senzor meri u koracima od 0,0625 °C, pa su 21,25 i 18,75 česta merenja.
  // Arduino String(v, 1) zaokružuje polovinu naviše (21,25 -> 21,3), pa tako i poruke.
  Nadzor n(19.0, 21.0);
  std::vector<std::string> poruke = meri(n, 0, 30 * S, 21.25);
  TEST_ASSERT_EQUAL(1, poruke.size());
  TEST_ASSERT_EQUAL(0, poruke[0].find("🔥 Prevruće je: 21,3 °C"));

  Nadzor m(19.0, 21.0);
  poruke = meri(m, 0, 30 * S, 18.75);
  TEST_ASSERT_EQUAL(0, poruke[0].find("🥶 Prehladno je: 18,8 °C"));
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
  return UNITY_END();
}
