// Logika nadzora: pravila uzbuna, bez hardvera.
// Ne zna za WiFi, Telegram, millis() ni senzor. Vreme i temperatura joj se prosleđuju,
// a ona vraća poruke za slanje i da li je uzbuna aktivna (za lampicu).
// Kompajlira se i za ESP32 i za računar (testovi: `pio test -e native`).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Šta je nadzor odlučio posle jednog merenja
struct Odluka {
  std::vector<std::string> poruke;  // za Telegram, redom
  bool uzbuna = false;              // poslednje merenje je van opsega ili je senzor u kvaru
};

class Nadzor {
 public:
  Nadzor(float donjaGranica, float gornjaGranica);

  // Zove se posle svakog merenja. sadMs je vreme u ms (npr. millis(); prelazak preko nule je u redu),
  // t je temperatura onako kako je senzor vratio (−127 i 85 su greška senzora).
  Odluka merenje(uint32_t sadMs, float t);

  // −127 (senzor se ne javlja) i 85 (senzor nije stigao da izmeri) nisu prave temperature
  static bool greskaSenzora(float t);

  // Delovi teksta koje koriste i druge poruke (npr. /temp)
  static std::string broj(float v);  // 20.34 -> "20,3", 19.0 -> "19"
  std::string opseg() const;         // "(cilj 19–21 °C)"

 private:
  enum Stanje { U_REDU, HLADNO, TOPLO, BEZ_SENZORA };

  Stanje trenutnoStanje(float t) const;
  std::string opisUzbune(Stanje s, float t) const;

  float donja_, gornja_;
  Stanje prijavljeno_ = U_REDU;  // stanje o kome smo poslednji put poslali poruku
  Stanje kandidat_ = U_REDU;     // stanje koje trenutno merimo, ali još nije potvrđeno
  uint32_t kandidatOd_ = 0;
  uint32_t pocetakUzbune_ = 0;
  uint32_t poslednjeUpozorenje_ = 0;
};
