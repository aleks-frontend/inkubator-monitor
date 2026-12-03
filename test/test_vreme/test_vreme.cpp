// Testovi za tačno vreme. Rade na računaru: `pio test -e native`.
#include <unity.h>
#include "vreme.h"

#include <cstdlib>

// Pločica postavlja zonu preko configTzTime(ZONA_BEOGRAD, ...); ovde isto, samo bez NTP-a
void setUp() {
  setenv("TZ", ZONA_BEOGRAD, 1);
  tzset();
}
void tearDown() {}

void test_tacka_od_pre_sinhronizacije_dobija_vreme_unazad() {
  // Tačka je upisana u 60. s posle paljenja, a NTP je stigao u 600. s
  time_t sad = 1764770400;  // 03.12.2025. 15:00:00 po Beogradu
  TEST_ASSERT_EQUAL_INT64(sad - 540, vremeUnazad(sad, 600000, 60000));
}

void test_vreme_unazad_i_kad_millis_predje_preko_nule() {
  // millis() se vrati na 0 posle ~49 dana: tačka 10 s pre nule, sad 20 s posle
  time_t sad = 1764770400;
  TEST_ASSERT_EQUAL_INT64(sad - 30, vremeUnazad(sad, 20000, UINT32_MAX - 10000 + 1));
}

void test_vreme_nije_poznato_pre_ntp() {
  // Pre sinhronizacije sat pločice kreće od 1970.
  TEST_ASSERT_FALSE(vremeJePoznato(0));
  TEST_ASSERT_FALSE(vremeJePoznato(600));  // 10 min posle paljenja
  TEST_ASSERT_TRUE(vremeJePoznato(1764770400));
}

void test_zimsko_vreme_je_utc_plus_1() {
  TEST_ASSERT_EQUAL_STRING("03.12.2026. 14:30:05", lokalnoVreme(1796304605).c_str());  // 13:30:05 UTC
}

void test_letnje_vreme_pocinje_poslednje_nedelje_marta() {
  // 29.03.2026. u 2:00 kazaljke idu na 3:00
  TEST_ASSERT_EQUAL_STRING("29.03.2026. 01:59:59", lokalnoVreme(1774745999).c_str());
  TEST_ASSERT_EQUAL_STRING("29.03.2026. 03:00:00", lokalnoVreme(1774746000).c_str());
}

void test_zimsko_vreme_pocinje_poslednje_nedelje_oktobra() {
  // 25.10.2026. u 3:00 kazaljke se vraćaju na 2:00
  TEST_ASSERT_EQUAL_STRING("25.10.2026. 02:59:59", lokalnoVreme(1792889999).c_str());
  TEST_ASSERT_EQUAL_STRING("25.10.2026. 02:00:00", lokalnoVreme(1792890000).c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_tacka_od_pre_sinhronizacije_dobija_vreme_unazad);
  RUN_TEST(test_vreme_unazad_i_kad_millis_predje_preko_nule);
  RUN_TEST(test_vreme_nije_poznato_pre_ntp);
  RUN_TEST(test_zimsko_vreme_je_utc_plus_1);
  RUN_TEST(test_letnje_vreme_pocinje_poslednje_nedelje_marta);
  RUN_TEST(test_zimsko_vreme_pocinje_poslednje_nedelje_oktobra);
  return UNITY_END();
}
