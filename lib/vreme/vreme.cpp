#include "vreme.h"

const char* const ZONA_BEOGRAD = "CET-1CEST,M3.5.0,M10.5.0/3";

time_t vremeUnazad(time_t sad, uint32_t sadMs, uint32_t ranijeMs) {
  return sad - (time_t)((sadMs - ranijeMs) / 1000);
}

static const time_t POCETAK_2024 = 1704067200;  // 01.01.2024. 00:00 UTC

bool vremeJePoznato(time_t sad) { return sad >= POCETAK_2024; }

std::string lokalnoVreme(time_t t) {
  struct tm lokalno;
  localtime_r(&t, &lokalno);
  char tekst[24];
  strftime(tekst, sizeof(tekst), "%d.%m.%Y. %H:%M:%S", &lokalno);
  return tekst;
}
