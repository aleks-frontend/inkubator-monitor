#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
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

void setup() {
  Serial.begin(115200);
  pinMode(LAMPICA, OUTPUT);

  delay(2000);                          // da monitor stigne da se poveže
  WiFi.mode(WIFI_STA);                  // STA = klijent, kao telefon
  WiFi.begin(WIFI_IME, WIFI_LOZINKA);
  Serial.print("Povezujem se");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("Povezan! Adresa: ");
  Serial.println(WiFi.localIP());

  senzori.begin();                  // potraži senzore na liniji
  Serial.print("Pronadjeno senzora: ");
  Serial.println(senzori.getDeviceCount());

  server.on("/", posaljiStranicu);        // http://adresa/      -> stranica
  server.on("/temp", posaljiTemperaturu); // http://adresa/temp  -> samo broj
  server.begin();
  Serial.print("Web stranica: http://");
  Serial.println(WiFi.localIP());
}

void loop() {
  server.handleClient();            // odgovori telefonu ako nešto traži
  treptiLampicom();                 // signalna lampica

  // Meri na svake 2 sekunde, ali bez delay(): da server za to vreme ne bi "spavao"
  if (millis() - poslednjeMerenje >= 2000) {
    poslednjeMerenje = millis();
    izmeriIIspisi();
  }
}
