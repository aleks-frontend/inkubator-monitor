#include "telegram.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "tajne.h"

const int DUZINA_PORUKE = 512;        // najviše znakova u jednoj poruci
const int MESTA_U_REDU = 10;          // koliko poruka može da čeka na slanje
const int MESTA_ZA_KOMANDE = 5;       // komande koje čekaju da ih loop() obradi
const int NAJVISE_DUGMADI = 2;        // dugmad u jednom redu ispod poruke
const int CEKANJE_KOMANDE = 10;       // s: koliko Telegram drži vezu otvorenu dok čeka komandu
const int PAUZA_POSLE_GRESKE = 5000;  // ms

// Heartbeat (znak života): na svakih 5 min javljamo healthchecks.io da smo živi.
// Ako se ne javimo 10 min (5 + 5 grace), ON šalje uzbunu, npr. kad nestane struje.
const unsigned long PERIOD_PINGA = 5UL * 60 * 1000;   // ms, isto kao Period na sajtu
const unsigned long PONOVI_PING = 30000;              // ms: posle neuspelog pinga probaj brzo opet
static unsigned long sledeciPing = 0;                 // 0 = pinguj čim se povežemo

struct Poruka {
  char tekst[DUZINA_PORUKE];
  uint8_t brojDugmadi;
  char dugmeTekst[NAJVISE_DUGMADI][40];
  char dugmePodatak[NAJVISE_DUGMADI][16];  // Telegram dozvoljava do 64 bajta
};

static QueueHandle_t red;             // red poruka između glavnog programa i zadatka
static QueueHandle_t komande;         // red komandi od zadatka ka loop()
static bool meniPostavljen = false;   // meni komandi (dugme „Menu“) je registrovan
static WiFiClientSecure klijent;      // HTTPS veza ka api.telegram.org
static long sledecaKomanda = 0;       // broj sledeće komande koju čekamo (Telegram "offset")
static bool preskociStare = true;     // komande poslate dok je pločica bila ugašena ignorišemo

// Adresa sadrži token, zato je nikad ne ispisujemo na Serial
static String adresa(const char* metoda) {
  return String("https://api.telegram.org/bot") + TELEGRAM_TOKEN + "/" + metoda;
}

// Pošalji JSON telo Telegram metodi. Vraća HTTP kod: 200 = uspeh, negativan = nema veze.
static int pozovi(const char* metoda, const JsonDocument& doc) {
  String telo;
  serializeJson(doc, telo);
  HTTPClient http;
  http.begin(klijent, adresa(metoda));
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(10000);
  int kod = http.POST(telo);
  http.end();
  return kod;
}

// Pošalji jednu poruku, sa dugmadima u jednom redu ispod teksta (inline keyboard)
static int posaljiOdmah(const Poruka& p) {
  JsonDocument doc;
  doc["chat_id"] = TELEGRAM_CHAT_ID;
  doc["text"] = p.tekst;
  if (p.brojDugmadi > 0) {
    JsonArray dugmad = doc["reply_markup"]["inline_keyboard"].add<JsonArray>();
    for (int i = 0; i < p.brojDugmadi; i++) {
      JsonObject d = dugmad.add<JsonObject>();
      d["text"] = p.dugmeTekst[i];
      d["callback_data"] = p.dugmePodatak[i];
    }
  }
  return pozovi("sendMessage", doc);
}

static int posaljiOdmah(const char* tekst) {
  Poruka p;
  strlcpy(p.tekst, tekst, sizeof(p.tekst));
  p.brojDugmadi = 0;
  return posaljiOdmah(p);
}

// Telegramu se mora potvrditi svaki pritisak, inače dugme ostaje da se „vrti“
static void potvrdiPritisak(const char* id) {
  JsonDocument doc;
  doc["callback_query_id"] = id;
  pozovi("answerCallbackQuery", doc);
}

// Meni komandi (dugme „Menu“ pored polja za kucanje), sa opisima
static void postaviMeni() {
  JsonDocument doc;
  const char* spisak[][2] = {
      {"status", "Stanje ciklusa, dan i temperatura"},
      {"temp", "Trenutna temperatura"},
      {"pocni", "Počni ciklus inkubacije"},
      {"zavrsi", "Završi ciklus inkubacije"},
  };
  for (auto& k : spisak) {
    JsonObject o = doc["commands"].add<JsonObject>();
    o["command"] = k[0];
    o["description"] = k[1];
  }
  int kod = pozovi("setMyCommands", doc);
  if (kod == 200) Serial.println("Telegram: meni komandi je postavljen");
  else Serial.printf("Telegram: meni komandi nije postavljen (kod %d)\n", kod);
  // Ponovni pokušaj ima smisla samo kad nije bilo veze; 4xx se ne bi popravio
  meniPostavljen = kod > 0;
}

// "/status@ImeBota argumenti" -> komanda; false za nepoznatu komandu
static bool komandaIzTeksta(const char* tekst, Komanda& k) {
  String ime = tekst;
  int kraj = ime.indexOf(' ');
  if (kraj >= 0) ime = ime.substring(0, kraj);
  kraj = ime.indexOf('@');
  if (kraj >= 0) ime = ime.substring(0, kraj);
  if (ime == "/temp") k = Komanda::TEMP;
  else if (ime == "/status" || ime == "/start") k = Komanda::STATUS;
  else if (ime == "/pocni") k = Komanda::POCNI;
  else if (ime == "/zavrsi") k = Komanda::ZAVRSI;
  else return false;
  return true;
}

static void predajKomandu(Komanda k) {
  if (xQueueSend(komande, &k, 0) != pdTRUE) Serial.println("Telegram: red komandi je pun");
}

// Pitaj Telegram da li je stigla neka komanda. Telegram drži vezu otvorenu do
// CEKANJE_KOMANDE sekundi i javi se odmah čim komanda stigne ("long polling").
static bool proveriKomande() {
  // allowed_updates=["message","callback_query"]: kucane komande i pritisci na dugmad
  String url = adresa("getUpdates") +
               "?allowed_updates=%5B%22message%22%2C%22callback_query%22%5D";
  if (preskociStare) url += "&offset=-1&timeout=0";   // samo najnovija, da saznamo broj
  else url += "&offset=" + String(sledecaKomanda) + "&timeout=" + String(CEKANJE_KOMANDE);

  HTTPClient http;
  http.begin(klijent, url);
  http.setTimeout((CEKANJE_KOMANDE + 5) * 1000);
  int kod = http.GET();
  if (kod != 200) {
    http.end();
    Serial.printf("Telegram: provera komandi nije uspela (kod %d)\n", kod);
    return false;
  }

  // Iz odgovora uzmi samo ono što nam treba, da se ne troši memorija
  JsonDocument filter;
  filter["result"][0]["update_id"] = true;
  filter["result"][0]["message"]["chat"]["id"] = true;
  filter["result"][0]["message"]["text"] = true;
  filter["result"][0]["callback_query"]["id"] = true;
  filter["result"][0]["callback_query"]["message"]["chat"]["id"] = true;
  filter["result"][0]["callback_query"]["data"] = true;
  JsonDocument doc;
  deserializeJson(doc, http.getString(), DeserializationOption::Filter(filter));
  http.end();

  long long mojChat = atoll(TELEGRAM_CHAT_ID);
  for (JsonObject u : doc["result"].as<JsonArray>()) {
    sledecaKomanda = u["update_id"].as<long>() + 1;   // ovu smo videli, sledeći put traži novije
    if (preskociStare) continue;

    // Odgovaramo samo tebi: bota može da nađe bilo ko, ali ne sme da dobije podatke
    // niti da pokrene ili završi ciklus. Tuđe komande i dugmad se ignorišu.
    JsonObject pritisak = u["callback_query"];
    if (!pritisak.isNull()) {
      if (pritisak["message"]["chat"]["id"].as<long long>() != mojChat) continue;
      potvrdiPritisak(pritisak["id"] | "");
      const char* podatak = pritisak["data"] | "";
      Serial.printf("Telegram: pritisnuto dugme %s\n", podatak);
      Akcija a;
      if (!akcijaIzPodatka(podatak, a)) continue;
      switch (a) {
        case Akcija::POCNI: predajKomandu(Komanda::POCNI); break;
        case Akcija::ZAVRSI: predajKomandu(Komanda::ZAVRSI); break;
        case Akcija::NASTAVI: predajKomandu(Komanda::NASTAVI); break;
      }
      continue;
    }

    if (u["message"]["chat"]["id"].as<long long>() != mojChat) continue;
    const char* tekst = u["message"]["text"] | "";
    Serial.printf("Telegram: stigla komanda %s\n", tekst);
    Komanda k;
    if (komandaIzTeksta(tekst, k)) {
      predajKomandu(k);
    } else {
      posaljiOdmah("🐥 Ja sam čuvar inkubatora. Javljam se sam kad temperatura izađe iz opsega.\n"
                   "/status: stanje ciklusa, dan i temperatura\n"
                   "/temp: trenutna temperatura\n"
                   "/pocni i /zavrsi: početak i kraj ciklusa");
    }
  }
  preskociStare = false;
  return true;
}

// Javi healthchecks.io "živ sam". Adresa je tajna, pa je ne ispisujemo.
static void posaljiPing() {
  HTTPClient http;
  http.begin(klijent, HEALTHCHECK_URL);
  http.setTimeout(10000);
  int kod = http.GET();
  http.end();
  if (kod == 200) {
    Serial.println("Heartbeat: ping poslat");
    sledeciPing = millis() + PERIOD_PINGA;
  } else {
    Serial.printf("Heartbeat: ping nije uspeo (kod %d), probaću za 30 s\n", kod);
    sledeciPing = millis() + PONOVI_PING;
  }
}

// Pozadinski zadatak: vrti se zauvek, nezavisno od loop()
static void zadatak(void*) {
  klijent.setInsecure();  // ne proveravamo sertifikat servera; jednostavnije, a za ovo dovoljno
  Poruka p;
  bool imaPoruku = false;

  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }

    // Prvo pošalji sve poruke koje čekaju (uzbune su važnije od komandi)
    if (!imaPoruku) imaPoruku = (xQueueReceive(red, &p, 0) == pdTRUE);
    if (imaPoruku) {
      int kod = posaljiOdmah(p);
      if (kod == 200) {
        Serial.println("Telegram: poruka poslata");
        imaPoruku = false;
        continue;
      }
      Serial.printf("Telegram: slanje nije uspelo (kod %d), probaću ponovo\n", kod);
      if (kod == 400 || kod == 401 || kod == 403 || kod == 404) {
        // Ponovni pokušaj ne bi pomogao: pogrešan token ili chat ID
        Serial.println("Telegram: proveri TELEGRAM_TOKEN i TELEGRAM_CHAT_ID u tajne.h");
        imaPoruku = false;
      }
      vTaskDelay(pdMS_TO_TICKS(PAUZA_POSLE_GRESKE));
      continue;
    }

    // (signed) poređenje radi i kad se millis() posle ~49 dana vrati na nulu
    if (sledeciPing == 0 || (long)(millis() - sledeciPing) >= 0) {
      posaljiPing();
      continue;
    }

    if (!meniPostavljen) {
      postaviMeni();
      if (!meniPostavljen) vTaskDelay(pdMS_TO_TICKS(PAUZA_POSLE_GRESKE));  // nema veze: ne vrti se
      continue;
    }

    if (!proveriKomande()) vTaskDelay(pdMS_TO_TICKS(PAUZA_POSLE_GRESKE));
  }
}

void pokreniTelegram() {
  red = xQueueCreate(MESTA_U_REDU, sizeof(Poruka));
  komande = xQueueCreate(MESTA_ZA_KOMANDE, sizeof(Komanda));
  // Jezgro 0: loop() radi na jezgru 1, pa se ne smetaju
  xTaskCreatePinnedToCore(zadatak, "telegram", 12288, nullptr, 1, nullptr, 0);
}

void posaljiTelegram(const String& tekst, const std::vector<Dugme>& dugmad) {
  Poruka p;
  strlcpy(p.tekst, tekst.c_str(), sizeof(p.tekst));
  p.brojDugmadi = 0;
  for (const Dugme& d : dugmad) {
    if (p.brojDugmadi == NAJVISE_DUGMADI) break;
    strlcpy(p.dugmeTekst[p.brojDugmadi], d.tekst.c_str(), sizeof(p.dugmeTekst[0]));
    strlcpy(p.dugmePodatak[p.brojDugmadi], d.podatak.c_str(), sizeof(p.dugmePodatak[0]));
    p.brojDugmadi++;
  }
  if (xQueueSend(red, &p, 0) == pdTRUE) {
    Serial.print("Telegram: u redu za slanje: ");
    Serial.println(tekst);
  } else {
    Serial.println("Telegram: red je pun, poruka je preskočena");
  }
}

bool uzmiKomandu(Komanda& k) { return xQueueReceive(komande, &k, 0) == pdTRUE; }
