#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include "tajne.h"
#include <OneWire.h>
#include <DallasTemperature.h>

const int PIN_SENZOR = 4;           // žuta žica, preko reda 14
OneWire linija(PIN_SENZOR);         // 1-Wire linija na pinu 4
DallasTemperature senzori(&linija); // "prevodilac" za DS18B20

const float DONJA_GRANICA = 19.0;   // ispod ovoga je plavo (hladno)
const float GORNJA_GRANICA = 21.0;  // iznad ovoga je crveno (toplo)

const int LAMPICA = 2;              // plava lampica na pločici
const int SPORO_TREPTANJE = 1000;   // ms: temperatura u redu, "živ sam"
const int BRZO_TREPTANJE = 150;     // ms: temperatura van opsega, uzbuna!
bool uzbuna = false;                // da li je poslednje merenje van opsega
bool lampicaUpaljena = false;
unsigned long poslednjaPromenaLampice = 0;

WebServer server(80);               // web server na portu 80 (običan http://)

const char* IME_UREDJAJA = "inkubator";       // stranica će biti na http://inkubator.local
const unsigned long PAUZA_WIFI = 10000;       // ms: koliko čekamo pre novog pokušaja
const int BROJ_MREZA = sizeof(WIFI_MREZE) / sizeof(WIFI_MREZE[0]);
bool bioPovezan = false;                      // stanje veze pri prošloj proveri
bool skeniram = false;                        // da li upravo tražimo mreže
unsigned long poslednjiPokusajWiFi = 0;

float poslednjaTemp = DEVICE_DISCONNECTED_C;  // poslednje izmereno, za web stranicu
unsigned long poslednjeMerenje = 0;           // kad smo poslednji put merili (ms)

// Stranica koju telefon dobije. Sama sebi traži novu temperaturu na svake 2 sekunde.
const char STRANICA[] PROGMEM = R"HTML(<!doctype html>
<html lang="sr">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Inkubator</title>
<style>
  body { font-family: -apple-system, system-ui, sans-serif; background: #111; color: #eee;
         display: flex; flex-direction: column; align-items: center; justify-content: center;
         min-height: 100vh; margin: 0; }
  #temp { font-size: 22vw; font-weight: 700; }
  #poruka { font-size: 1.6rem; text-align: center; padding: 0 1.5rem; margin-top: .5rem; }
  #status { font-size: 1rem; opacity: .5; margin-top: 1.5rem; }
  .plava { color: #4da3ff; } .zelena { color: #4cd964; } .crvena { color: #ff453a; }
</style>
</head>
<body>
  <div id="temp">--.- °C</div>
  <div id="poruka">🥚 Pitam piliće kako su...</div>
  <div id="status">Učitavam...</div>
<script>
async function osvezi() {
  try {
    const r = await fetch('/temp');
    const d = await r.json();
    const el = document.getElementById('temp');
    const st = document.getElementById('status');
    const po = document.getElementById('poruka');
    if (d.greska) {
      el.textContent = '--.- °C'; el.className = '';
      po.textContent = '🙈 Termometar se sakrio, proveri žice!';
      st.textContent = 'Senzor se ne javlja';
      return;
    }
    el.textContent = d.t.toFixed(2) + ' °C';
    if (d.t < d.donja) {
      el.className = 'plava';
      po.textContent = '🥶❄️ Pilići se smrzavaju! Već traže jaknice i šal. 🧣';
    } else if (d.t <= d.gornja) {
      el.className = 'zelena';
      po.textContent = '🐣💛 Temperatura je taman, vaši pilići su srećni!';
    } else {
      el.className = 'crvena';
      po.textContent = '🔥🍳 Upomoć, pilići se kuvaju! Spremaju se za čorbu! 🔥';
    }
    st.textContent = 'Osveženo ' + new Date().toLocaleTimeString('sr');
  } catch (e) {
    document.getElementById('status').textContent = 'Nema veze sa pločicom';
  }
}
osvezi();
setInterval(osvezi, 2000);
</script>
</body>
</html>)HTML";

void posaljiStranicu() {
  server.send_P(200, "text/html; charset=utf-8", STRANICA);
}

void posaljiTemperaturu() {
  String json;
  if (poslednjaTemp == DEVICE_DISCONNECTED_C) {
    json = "{\"greska\":true}";
  } else {
    json = "{\"t\":" + String(poslednjaTemp, 2) +
           ",\"donja\":" + String(DONJA_GRANICA, 1) +
           ",\"gornja\":" + String(GORNJA_GRANICA, 1) + "}";
  }
  server.send(200, "application/json", json);
}

void izmeriIIspisi() {
  senzori.requestTemperatures();    // "izmeri sad" (traje do 0,75 s)
  float t = senzori.getTempCByIndex(0);
  poslednjaTemp = t;

  if (t == DEVICE_DISCONNECTED_C) { // biblioteka vraća -127 kad ne razume senzor
    uzbuna = true;                  // i neispravan senzor je razlog za uzbunu
    Serial.println("Greska: senzor se ne javlja (-127). Proveri zice i otpornik.");
    return;
  }

  uzbuna = (t < DONJA_GRANICA || t > GORNJA_GRANICA);

  // ANSI kodovi boja: terminal ih ne ispisuje, nego njima menja boju teksta
  if (t < DONJA_GRANICA) {
    Serial.print("\033[34m");       // plava: hladno
  } else if (t <= GORNJA_GRANICA) {
    Serial.print("\033[32m");       // zelena: u redu
  } else {
    Serial.print("\033[31m");       // crvena: toplo
  }
  Serial.print("Temperatura: ");
  Serial.print(t, 2);               // dve decimale
  Serial.print(" C");
  Serial.println("\033[0m");        // vrati normalnu boju
}

// Pali/gasi lampicu bez delay(): sporo kad je sve u redu, brzo kad je uzbuna
void treptiLampicom() {
  int interval = uzbuna ? BRZO_TREPTANJE : SPORO_TREPTANJE;
  if (millis() - poslednjaPromenaLampice >= interval) {
    poslednjaPromenaLampice = millis();
    lampicaUpaljena = !lampicaUpaljena;
    digitalWrite(LAMPICA, lampicaUpaljena ? HIGH : LOW);
  }
}

// Pokreni pretragu mreža u pozadini: scanNetworks(true) se vraća odmah, ne čeka
void pokreniPretragu() {
  Serial.println("WiFi: tražim poznate mreže...");
  WiFi.disconnect();                // prekini stare pokušaje da ne smetaju pretrazi
  WiFi.scanNetworks(true);
  skeniram = true;
  poslednjiPokusajWiFi = millis();
}

// Od pronađenih mreža izaberi najjaču koja je na našem spisku i poveži se na nju
void poveziNaNajjacu(int pronadjeno) {
  int najbolja = -1;                // indeks u WIFI_MREZE
  int najjaciSignal = -1000;        // dBm: bliže nuli = jači signal
  for (int i = 0; i < pronadjeno; i++) {
    for (int j = 0; j < BROJ_MREZA; j++) {
      if (WiFi.SSID(i) == WIFI_MREZE[j].ime && WiFi.RSSI(i) > najjaciSignal) {
        najbolja = j;
        najjaciSignal = WiFi.RSSI(i);
      }
    }
  }
  WiFi.scanDelete();                // oslobodi memoriju rezultata pretrage

  if (najbolja < 0) {
    Serial.println("WiFi: nijedna poznata mreža nije u dometu, probaću ponovo.");
    return;
  }
  Serial.print("WiFi: povezujem se na ");
  Serial.print(WIFI_MREZE[najbolja].ime);
  Serial.print(" (signal ");
  Serial.print(najjaciSignal);
  Serial.println(" dBm)");
  WiFi.begin(WIFI_MREZE[najbolja].ime, WIFI_MREZE[najbolja].lozinka);
  poslednjiPokusajWiFi = millis();  // daj joj PAUZA_WIFI vremena da se poveže
}

// Zove se stalno iz loop(). Nikad ne čeka, pa merenje i lampica rade i bez WiFi-ja.
void proveriWiFi() {
  bool povezan = (WiFi.status() == WL_CONNECTED);

  if (povezan && !bioPovezan) {     // upravo smo se povezali
    Serial.print("WiFi: povezan na ");
    Serial.print(WiFi.SSID());
    Serial.print(", adresa ");
    Serial.println(WiFi.localIP());
    MDNS.end();                     // (ponovo) se predstavi mreži pod imenom
    if (MDNS.begin(IME_UREDJAJA)) {
      MDNS.addService("http", "tcp", 80);
    }
    Serial.print("Web stranica: http://");
    Serial.print(IME_UREDJAJA);
    Serial.print(".local  ili  http://");
    Serial.println(WiFi.localIP());
  } else if (!povezan && bioPovezan) {  // upravo smo izgubili vezu
    Serial.println("WiFi: veza izgubljena, pokušavam ponovo...");
    poslednjiPokusajWiFi = millis();    // prvo pusti WiFi da sam pokuša na istu mrežu
  }
  bioPovezan = povezan;
  if (povezan) return;

  if (skeniram) {
    int pronadjeno = WiFi.scanComplete();
    if (pronadjeno == WIFI_SCAN_RUNNING) return;  // još traži, proveri sledeći put
    skeniram = false;
    poveziNaNajjacu(pronadjeno);    // ako je pretraga pala, broj je negativan
    return;
  }

  if (millis() - poslednjiPokusajWiFi >= PAUZA_WIFI) {
    pokreniPretragu();
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(LAMPICA, OUTPUT);
  delay(2000);                      // da monitor stigne da se poveže

  senzori.begin();                  // potraži senzore na liniji
  Serial.print("Pronadjeno senzora: ");
  Serial.println(senzori.getDeviceCount());

  WiFi.mode(WIFI_STA);              // STA = klijent, kao telefon
  WiFi.setHostname(IME_UREDJAJA);   // ime koje se vidi i u ruteru
  pokreniPretragu();

  server.on("/", posaljiStranicu);        // http://adresa/      -> stranica
  server.on("/temp", posaljiTemperaturu); // http://adresa/temp  -> samo broj
  server.begin();
}

void loop() {
  proveriWiFi();                    // poveži se / ponovo se poveži, bez čekanja
  server.handleClient();            // odgovori telefonu ako nešto traži
  treptiLampicom();                 // signalna lampica

  // Meri na svake 2 sekunde, ali bez delay(): da server za to vreme ne bi "spavao"
  if (millis() - poslednjeMerenje >= 2000) {
    poslednjeMerenje = millis();
    izmeriIIspisi();
  }
}
