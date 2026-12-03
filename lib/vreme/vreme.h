// Tačno vreme: pločica ga dobija sa interneta (NTP), a ovde su delovi koji ne zavise od hardvera.
// Kompajlira se i za ESP32 i za računar (testovi: `pio test -e native`).
#pragma once
#include <cstdint>
#include <ctime>
#include <string>

// Europe/Belgrade: zimi UTC+1 (CET), leti UTC+2 (CEST), od poslednje nedelje marta u 2:00
// do poslednje nedelje oktobra u 3:00. Ovaj zapis razume i ESP32 (configTzTime).
extern const char* const ZONA_BEOGRAD;

// Vreme događaja koji se desio u ranijeMs (millis()), kad sad znamo da je u sadMs tačno `sad`.
// Tako tačke izmerene pre nego što je NTP stigao dobijaju pravo vreme unazad.
time_t vremeUnazad(time_t sad, uint32_t sadMs, uint32_t ranijeMs);

// Pre sinhronizacije sat pločice kreće od 1970, pa je vreme poznato tek kad je posle 2024.
bool vremeJePoznato(time_t sad);

// "03.12.2026. 14:30:05" po zoni koja je postavljena (na pločici: ZONA_BEOGRAD)
std::string lokalnoVreme(time_t t);
