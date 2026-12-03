// Logika nadzora: pravila uzbuna, bez hardvera.
// Ne zna za WiFi, Telegram, millis() ni senzor. Vreme i temperatura joj se prosleđuju,
// a ona vraća poruke za slanje i da li je uzbuna aktivna (za lampicu).
// Kompajlira se i za ESP32 i za računar (testovi: `pio test -e native`).
#pragma once
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

// Dugme ispod poruke u Telegramu. podatak se vraća kad ga korisnik pritisne.
struct Dugme {
  std::string tekst;
  std::string podatak;
};

// Odgovor korisniku: poruka sa dugmadima ispod nje
struct Odgovor {
  std::string tekst;
  std::vector<Dugme> dugmad;
  bool promena = false;  // stanje ciklusa se promenilo: sačuvaj ga odmah
};

// Šta je nadzor odlučio posle jednog merenja
struct Odluka {
  std::vector<std::string> poruke;  // za Telegram, redom
  std::vector<Odgovor> pitanja;     // poruke sa dugmadima koje nadzor šalje sam (predlog, pitanje,
                                    // podsetnik); Odgovor je samo oblik: tekst i dugmad. Šalju se posle poruka
  bool uzbuna = false;              // poslednje merenje je van opsega ili je senzor u kvaru
  bool promena = false;             // stanje ciklusa se promenilo (faza ili oznaka): sačuvaj ga odmah
};

// Faza ciklusa inkubacije:
//   NEMA_CIKLUSA ──[Počni]──▶ ZAGREVANJE ──(uđe u opseg)──▶ AKTIVAN (dan X od 21) ──[Završi]──▶ NEMA_CIKLUSA
// Bez korisnika (#8): posle predloga bez odgovora i 1 h u opsegu NEMA_CIKLUSA ──▶ AKTIVAN,
// a 25. dana AKTIVAN ──▶ NEMA_CIKLUSA.
enum class Faza : uint8_t { NEMA_CIKLUSA = 0, ZAGREVANJE = 1, AKTIVAN = 2 };

// Stanje ciklusa inkubacije. Malo je i važno: pločica ga čuva (NVS) odmah pri svakoj promeni.
struct Ciklus {
  Faza faza = Faza::NEMA_CIKLUSA;  // Nema ciklusa: uzbune su isključene
  // Unix vreme (s): u zagrevanju kad je počelo (za rok), u aktivnom ciklusu početak dana 1
  int64_t pocetak = 0;
  // Unix vreme „Počni“ ili samostalnog početka. Ne menja se kad zagrevanje pređe u
  // aktivan ciklus: tada `pocetak` postaje dan 1, a grafik crta ceo ciklus odavde.
  int64_t poceo = 0;
  // Oznake „već poslato“: čuvaju se, pa se predlozi i podsetnici ne ponavljaju posle restarta
  bool predlozeno = false;    // nema ciklusa: poslat je predlog „Da počnem ciklus?“
  bool pitanoHladno = false;  // aktivan ciklus: poslato je pitanje „hladan već 3 h, da li je završen?“
  uint8_t podsetnikDan = 0;   // aktivan ciklus: dan za koji je poslat podsetnik da se ciklus zatvori
  bool traje() const { return faza != Faza::NEMA_CIKLUSA; }  // zagrevanje ili aktivan
};

// Period kad pločica nije radila: od poslednjeg sačuvanog znaka života do paljenja.
// Pločica ga čuva na flešu i crta kao sivu zonu na grafiku.
struct Prekid {
  int64_t od = 0;          // Unix vreme (s)
  int64_t do_ = 0;
  bool bezStruje = false;  // restart zbog uključenja napajanja (inače: obični restart)
};

// Poruka pri paljenju, i period „nije radila“ ako ga je bilo
struct Pozdrav {
  Odgovor poruka;
  bool imaPrekid = false;
  Prekid prekid;
};

// Šta korisnik može da uradi sa ciklusom (dugme ili kucana komanda u Telegramu)
enum class Akcija { POCNI, ZAVRSI, NASTAVI };

// Podatak dugmeta ("pocni", "zavrsi", "nastavi") -> akcija. false ako podatak nije poznat (npr. staro dugme).
bool akcijaIzPodatka(const std::string& podatak, Akcija& a);

class Nadzor {
 public:
  Nadzor(float donjaGranica, float gornjaGranica);

  // Zove se posle svakog merenja. sadMs je vreme u ms (npr. millis(); prelazak preko nule je u redu),
  // sad je time(nullptr) (rok zagrevanja i početak ciklusa; pre NTP-a nije poznato),
  // t je temperatura onako kako je senzor vratio (−127 i 85 su greška senzora).
  Odluka merenje(uint32_t sadMs, time_t sad, float t);

  // Sačuvano stanje ciklusa, jednom pri paljenju
  void obnovi(const Ciklus& c) { ciklus_ = c; }
  const Ciklus& ciklus() const { return ciklus_; }

  // Poruka pri paljenju pločice. sad je time(nullptr) (pre NTP-a nije poznato, pa nema dana
  // ni trajanja), sadMs je millis() u tom trenutku (koliko je prošlo od paljenja),
  // ukljucenje = restart zbog uključenja napajanja (inače: obični restart),
  // poslednjiZivot = poslednji sačuvani trenutak kad je pločica radila (0 = ne zna se).
  Pozdrav paljenje(time_t sad, uint32_t sadMs, bool ukljucenje, int64_t poslednjiZivot) const;

  // Odgovori na /status (stanje, dan, temperatura i opseg, uz dugme za sledeći korak)
  // i /temp (temperatura, pa stanje i dan). t je poslednje merenje.
  Odgovor status(time_t sad, float t) const;
  std::string temp(time_t sad, float t) const;

  // Kratak opis stanja: „Nema aktivnog ciklusa“, „Zagrevanje“ ili „Dan 7 od 21“.
  // Bez tačnog vremena aktivan ciklus je „Ciklus aktivan“ (dan se ne izmišlja).
  std::string prikaz(time_t sad) const;

  // Akcija korisnika. sad je time(nullptr).
  Odgovor akcija(Akcija a, time_t sad);

  // −127 (senzor se ne javlja) i 85 (senzor nije stigao da izmeri) nisu prave temperature
  static bool greskaSenzora(float t);

  // Delovi teksta koje koriste i druge poruke (npr. /temp)
  static std::string broj(float v);  // 20.34 -> "20,3", 19.0 -> "19"
  std::string opseg() const;         // "(cilj 19–21 °C)"

 private:
  enum Stanje { U_REDU, HLADNO, TOPLO, BEZ_SENZORA };

  Stanje trenutnoStanje(float t) const;
  std::string opisUzbune(Stanje s, time_t sad, float t) const;
  std::string danTekst(time_t sad) const;
  int brojDana(time_t sad) const;  // dan aktivnog ciklusa, ili 0 dok nije poznat
  std::string stanjeTekst(time_t sad) const;
  std::string trajanjeZagrevanja(time_t sad) const;
  std::string temperaturaTekst(float t) const;
  void proveriKrajZagrevanja(uint32_t sadMs, time_t sad, float t, Odluka& odluka);
  void prepoznajPocetak(uint32_t sadMs, time_t sad, float t, Odluka& odluka);
  void proveriDan(time_t sad, Odluka& odluka);
  void pitajZaKraj(uint32_t sadMs, Odluka& odluka);
  void pocniSam(uint32_t sadMs, time_t sad, float t, Odluka& odluka);
  void zaboraviPrepoznavanje();
  void pocni(Faza faza, int64_t pocetak);
  void zatvori();

  float donja_, gornja_;
  Ciklus ciklus_;
  Stanje prijavljeno_ = U_REDU;  // stanje o kome smo poslednji put poslali poruku
  Stanje kandidat_ = U_REDU;     // stanje koje trenutno merimo, ali još nije potvrđeno
  uint32_t kandidatOd_ = 0;
  uint32_t pocetakUzbune_ = 0;
  uint32_t poslednjeUpozorenje_ = 0;
  uint32_t hladnoOd_ = 0;        // od kad je hladno (za pitanje da li je ciklus završen)
  // Zagrevanje: temperatura je u opsegu od kandidatZaKrajOd_, kraj čeka potvrdu kao i uzbune
  bool kandidatZaKraj_ = false;
  uint32_t kandidatZaKrajOd_ = 0;
  // Nema ciklusa: prepoznavanje da je inkubator upaljen (prelazak praga naviše, pa opseg)
  bool bioIspodPraga_ = false;  // od poslednjeg ciklusa (ili paljenja) videli smo ga hladnog
  bool kandidatZaPredlog_ = false;
  uint32_t kandidatZaPredlogOd_ = 0;
  bool uOpsegu_ = false;        // posle predloga: u opsegu bez prekida od uOpseguOd_
  uint32_t uOpseguOd_ = 0;
  bool ispodPraga_ = false;     // ispod praga bez prekida od ispodPragaOd_ (ugašen posle predloga)
  uint32_t ispodPragaOd_ = 0;
};
