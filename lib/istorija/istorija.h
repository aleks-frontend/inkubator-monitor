// Istorija temperature koja preživi restart: jedna tačka po minutu, za ~25 dana.
// Ne zna za LittleFS ni millis(): fleš je iza interfejsa Skladiste, a vreme se prosleđuje.
// Kompajlira se i za ESP32 i za računar (testovi: `pio test -e native`).
//
// Tačka je minutni prosek u stotinkama °C (16 bita). Mesto tačke određuje njen minut
// (Unix vreme / 60), pa vreme ne mora da se čuva uz svaku tačku. Minuti su podeljeni u
// segmente od 2048 minuta (~34 h): svaki segment je jedan fajl od najviše 4 KB, tj. jedan
// blok fleša, u koji se samo dopisuje. Minut bez tačke (pločica nije radila) je RUPA.
#pragma once
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <vector>

// Tačka bez vrednosti: senzor nije radio ili pločica nije radila
const int16_t RUPA = INT16_MIN;

int16_t uStotinke(float t);   // 20.34 -> 2034, NAN -> RUPA
float izStotinki(int16_t v);  // 2034 -> 20.34, RUPA -> NAN

// Fleš memorija, viđena kao numerisani segmenti tačaka. Na pločici: LittleFS.
class Skladiste {
 public:
  virtual ~Skladiste() {}
  virtual std::vector<uint32_t> segmenti() = 0;   // brojevi segmenata koji postoje
  virtual size_t velicina(uint32_t segment) = 0;  // koliko tačaka segment ima
  // Pročitaj do n tačaka od mesta `od`; vraća koliko je pročitano
  virtual size_t procitaj(uint32_t segment, size_t od, int16_t* tacke, size_t n) = 0;
  // Dopiši tačke na kraj segmenta (napravi ga ako ne postoji). Mora biti sve ili ništa:
  // ako struja nestane usred upisa, segment ostaje kakav je bio.
  virtual bool dopisi(uint32_t segment, const int16_t* tacke, size_t n) = 0;
  virtual void obrisi(uint32_t segment) = 0;
};

// Tačke za grafik, od najstarije ka najnovijoj.
// `korakMinuta` je razmak između susednih mesta: 1 dok prozor staje u ~1440 tačaka,
// inače 10 ili 60, da duži period ne pošalje desetine hiljada tačaka.
struct Prozor {
  std::vector<float> t;      // NAN gde nema podatka
  uint32_t korakMinuta = 1;  // razmak između mesta u `t`
  bool imaVreme = false;     // da li se zna pravo vreme tačaka
  time_t vreme = 0;          // vreme poslednje tačke (kad imaVreme)
  time_t od = 0;             // početak traženog prozora, i kad su vodeće rupe odsečene
  uint32_t ms = 0;           // millis() poslednje tačke (kad !imaVreme)
};

class Istorija {
 public:
  static const uint32_t TACAKA_U_SEGMENTU = 2048;  // 4 KB = jedan blok fleša
  static const size_t PAKET = 10;                  // upis na fleš na svakih 10 tačaka
  static const uint32_t CUVA_MINUTA = 25 * 24 * 60;

  explicit Istorija(Skladiste& skladiste);

  // Zove se jednom pri paljenju: gde je sačuvana istorija stala
  void ucitaj();

  // Nova minutna tačka (prosek, ili NAN kad senzor nije radio), upravo sad.
  // sadMs je millis(), sad je time(nullptr). Dok vreme nije poznato (pre NTP-a),
  // tačke čekaju u RAM-u i dobijaju vreme unazad kad ono stigne.
  void tacka(uint32_t sadMs, time_t sad, float prosek);

  // Poslednjih `minuta` minuta istorije (sačuvane i one koje još čekaju upis).
  // Dok vreme nije poznato, samo tačke od paljenja.
  Prozor poslednje(uint32_t minuta);

  // Tačke za grafik. `odMinuta` 0 znači poslednjih `minuta` minuta; inače od tog
  // minuta (Unix vreme / 60, trenutak „Počni“) do kraja, uključujući rupu na početku.
  // Duži prozor sabira se u korake od 10 min ili 1 h, najviše NAJVISE_NA_GRAFIKU tačaka.
  // Rupa i greška senzora (−127, 85) ne ulaze u prosek i ne postaju temperatura.
  Prozor zaGrafik(uint32_t odMinuta, uint32_t minuta);

  static const uint32_t NAJVISE_NA_GRAFIKU = 1440;

 private:
  struct BezVremena { uint32_t ms; int16_t v; };

  void smesti(uint32_t minut, int16_t v);
  void upisiPaket();
  void obrisiStare(uint32_t minut);
  void obrisiBuducnost(uint32_t minut);
  bool imaPodataka() const { return imaPoslednji_ || !paket_.empty(); }
  uint32_t poslednjiMinut() const;

  Skladiste& skladiste_;
  bool imaPoslednji_ = false;
  uint32_t poslednjiSacuvan_ = 0;   // poslednji minut koji je već na flešu
  uint32_t pocetakPaketa_ = 0;      // minut prve tačke u paketu
  std::vector<int16_t> paket_;      // uzastopni minuti koji čekaju upis
  std::vector<BezVremena> bezVremena_;  // tačke pre NTP-a
};
