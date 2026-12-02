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

// Istorija za grafik: jedna tačka u minutu (prosek merenja u tom minutu), poslednja 24 h.
// Čuva se u RAM-u, pa se briše kad pločica ostane bez struje.
const unsigned long KORAK_ISTORIJE = 60000;   // ms između dve tačke
const int BROJ_TACAKA = 24 * 60;              // 1440 tačaka = 24 h
float istorija[BROJ_TACAKA];                  // kružni bafer: najstarije se prepisuje
int brojSacuvanih = 0;                        // koliko je mesta popunjeno
int sledeceMesto = 0;                         // gde upisujemo sledeću tačku
float zbirMinuta = 0;                         // zbir ispravnih merenja u ovom minutu
int brojMerenjaMinuta = 0;
unsigned long poslednjaTacka = 0;             // kad je upisana poslednja tačka (ms)

// Stranica koju telefon dobije. Sama sebi traži novu temperaturu na svake 2 sekunde,
// a istoriju za grafik na svaki minut.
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

  /* Dugme na dnu ekrana */
  #otvori { position: fixed; bottom: 1.5rem; left: 50%; transform: translateX(-50%);
            background: #2c2c2e; color: #eee; border: 0; border-radius: 999px;
            padding: .7rem 1.4rem; font-size: 1rem; }

  /* Zatamnjena pozadina iza panela; klik na nju zatvara panel */
  #pozadina { position: fixed; inset: 0; background: rgba(0, 0, 0, .5);
              opacity: 0; pointer-events: none; transition: opacity .3s; }
  /* Panel sa grafikom: sakriven ispod ekrana, klizne nagore kad se otvori */
  #panel { position: fixed; left: 0; right: 0; bottom: 0; max-width: 720px; margin: 0 auto;
           background: #1c1c1e; border-radius: 20px 20px 0 0; padding: 1rem 1rem 1.5rem;
           box-sizing: border-box; transform: translateY(100%); transition: transform .3s; }
  body.otvoren #pozadina { opacity: 1; pointer-events: auto; }
  body.otvoren #panel { transform: translateY(0); }

  #zaglavlje { display: flex; justify-content: space-between; align-items: center; }
  #zaglavlje h2 { font-size: 1.1rem; margin: 0; }
  #zatvori { background: none; border: 0; color: #888; font-size: 1.4rem; padding: 0 .3rem; }
  #periodi { margin-top: .8rem; }
  #periodi button { background: #2c2c2e; color: #eee; border: 0; border-radius: 8px;
                    padding: .4rem .8rem; font-size: .9rem; margin-right: .3rem; }
  #periodi button.izabran { background: #4cd964; color: #111; font-weight: 600; }
  #grafik { width: 100%; height: 240px; display: block; margin-top: .8rem; }
  #brojke { display: flex; justify-content: space-around; margin-top: .8rem; font-size: .95rem; }
  #brojke span { opacity: .6; }
  button { cursor: pointer; }      /* ruka na svim dugmićima */
</style>
</head>
<body>
  <div id="temp">--.- °C</div>
  <div id="poruka">🥚 Pitam piliće kako su...</div>
  <div id="status">Učitavam...</div>

  <button id="otvori">📈 Istorija</button>
  <div id="pozadina"></div>
  <div id="panel">
    <div id="zaglavlje">
      <h2>📈 Istorija</h2>
      <button id="zatvori" aria-label="Zatvori">✕</button>
    </div>
    <div id="periodi">
      <button data-sati="1">1 h</button>
      <button data-sati="6">6 h</button>
      <button data-sati="24" class="izabran">24 h</button>
    </div>
    <canvas id="grafik"></canvas>
    <div id="brojke">
      <div><span>min</span> <b id="min">--</b></div>
      <div><span>prosek</span> <b id="prosek">--</b></div>
      <div><span>max</span> <b id="max">--</b></div>
    </div>
  </div>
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
      po.textContent = '🐧 Pilići polako postaju pingvini! Ugrejte ih brzo! ❄️';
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

// ---------- Grafik ----------
let ist = null;          // poslednji odgovor sa /istorija
let ucitano = 0;         // kad smo ga dobili (ms, sat telefona)
let sati = 24;           // izabrani period

async function ucitajIstoriju() {
  try {
    const r = await fetch('/istorija');
    ist = await r.json();
    ucitano = Date.now();
    crtaj();
  } catch (e) {}
}

function crtaj() {
  const c = document.getElementById('grafik');
  const dpr = window.devicePixelRatio || 1;       // oštar crtež na telefonu
  const w = c.clientWidth, h = c.clientHeight;
  c.width = w * dpr; c.height = h * dpr;
  const g = c.getContext('2d');
  g.scale(dpr, dpr);
  g.clearRect(0, 0, w, h);
  g.font = '11px -apple-system, system-ui, sans-serif';
  if (!ist) return;

  // Pločica nema sat, pa vreme svake tačke računamo unazad od trenutka učitavanja
  const kraj = Date.now();
  const pocetak = kraj - sati * 3600 * 1000;
  const n = ist.t.length;
  const tacke = [];
  for (let i = 0; i < n; i++) {
    const vreme = ucitano - (ist.starost + (n - 1 - i) * ist.korak) * 1000;
    if (vreme >= pocetak) tacke.push([vreme, ist.t[i]]);
  }
  const vrednosti = tacke.map(t => t[1]).filter(v => v !== null);

  // Min / prosek / max
  const fmt = v => v.toFixed(1) + ' °C';
  if (vrednosti.length) {
    document.getElementById('min').textContent = fmt(Math.min(...vrednosti));
    document.getElementById('max').textContent = fmt(Math.max(...vrednosti));
    document.getElementById('prosek').textContent =
      fmt(vrednosti.reduce((a, b) => a + b, 0) / vrednosti.length);
  } else {
    ['min', 'prosek', 'max'].forEach(id => document.getElementById(id).textContent = '--');
  }

  // Opseg osa: uvek se vidi i zelena zona dozvoljene temperature
  const yMin = Math.floor(Math.min(ist.donja, ...vrednosti) - 0.5);
  const yMax = Math.ceil(Math.max(ist.gornja, ...vrednosti) + 0.5);
  const L = 34, R = 8, T = 8, B = 22;               // margine za brojeve na osama
  const x = t => L + (t - pocetak) / (kraj - pocetak) * (w - L - R);
  const y = v => T + (yMax - v) / (yMax - yMin) * (h - T - B);

  // Zelena zona: dozvoljeni opseg
  g.fillStyle = 'rgba(76, 217, 100, 0.15)';
  g.fillRect(L, y(ist.gornja), w - L - R, y(ist.donja) - y(ist.gornja));

  // Horizontalne linije i stepeni levo
  const raspon = yMax - yMin;
  const korakY = raspon <= 4 ? 0.5 : raspon <= 10 ? 1 : 2;
  g.strokeStyle = '#333'; g.fillStyle = '#888'; g.lineWidth = 1;
  g.textAlign = 'right'; g.textBaseline = 'middle';
  for (let v = Math.ceil(yMin / korakY) * korakY; v <= yMax; v += korakY) {
    g.beginPath(); g.moveTo(L, y(v)); g.lineTo(w - R, y(v)); g.stroke();
    g.fillText(Number.isInteger(v) ? v : v.toFixed(1), L - 6, y(v));
  }

  // Vreme dole
  g.textAlign = 'center'; g.textBaseline = 'top';
  for (let i = 0; i <= 4; i++) {
    const t = pocetak + (kraj - pocetak) * i / 4;
    const tekst = new Date(t).toLocaleTimeString('sr', { hour: '2-digit', minute: '2-digit' });
    g.fillText(tekst, Math.min(Math.max(x(t), L + 16), w - R - 16), h - B + 6);
  }

  if (!vrednosti.length) {
    g.fillStyle = '#aaa'; g.textBaseline = 'middle'; g.font = '14px -apple-system, system-ui, sans-serif';
    g.fillText('Prva tačka stiže za minut 🐣', (L + w - R) / 2, (T + h - B) / 2);
    return;
  }

  // Linija temperature (prekida se gde senzor nije radio)
  g.strokeStyle = '#eee'; g.lineWidth = 2; g.lineJoin = 'round';
  g.beginPath();
  let olovkaDole = false;
  for (const [t, v] of tacke) {
    if (v === null) { olovkaDole = false; continue; }
    if (olovkaDole) g.lineTo(x(t), y(v)); else g.moveTo(x(t), y(v));
    olovkaDole = true;
  }
  g.stroke();

  // Tačka na poslednjem merenju, u boji stanja
  const posl = [...tacke].reverse().find(t => t[1] !== null);
  g.fillStyle = posl[1] < ist.donja ? '#4da3ff' : posl[1] > ist.gornja ? '#ff453a' : '#4cd964';
  g.beginPath(); g.arc(x(posl[0]), y(posl[1]), 4, 0, 2 * Math.PI); g.fill();
}

document.querySelectorAll('#periodi button').forEach(b => b.onclick = () => {
  document.querySelectorAll('#periodi button').forEach(d => d.classList.remove('izabran'));
  b.classList.add('izabran');
  sati = Number(b.dataset.sati);
  crtaj();
});
window.addEventListener('resize', crtaj);

// Otvaranje i zatvaranje panela: samo dodamo/skinemo klasu, CSS radi animaciju
document.getElementById('otvori').onclick = () => {
  document.body.classList.add('otvoren');
  ucitajIstoriju();                 // sveži podaci čim se panel otvori
};
document.getElementById('zatvori').onclick = () => document.body.classList.remove('otvoren');
document.getElementById('pozadina').onclick = () => document.body.classList.remove('otvoren');

osvezi();
setInterval(osvezi, 2000);
ucitajIstoriju();
setInterval(ucitajIstoriju, 60000);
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

// Upiši prosek proteklog minuta u istoriju (ili "rupu" ako senzor nije radio)
void sacuvajTacku() {
  float tacka = brojMerenjaMinuta > 0 ? zbirMinuta / brojMerenjaMinuta : NAN;
  istorija[sledeceMesto] = tacka;
  sledeceMesto = (sledeceMesto + 1) % BROJ_TACAKA;  // posle poslednjeg mesta, kreni od nule
  if (brojSacuvanih < BROJ_TACAKA) brojSacuvanih++;
  zbirMinuta = 0;
  brojMerenjaMinuta = 0;
}

// http://adresa/istorija -> sve tačke, od najstarije ka najnovijoj
void posaljiIstoriju() {
  int prva = (brojSacuvanih < BROJ_TACAKA) ? 0 : sledeceMesto;  // najstarija tačka
  String json;
  json.reserve(brojSacuvanih * 7 + 100);      // unapred zauzmi memoriju (~10 KB)
  json = "{\"korak\":" + String(KORAK_ISTORIJE / 1000) +
         ",\"starost\":" + String((millis() - poslednjaTacka) / 1000) +  // pre koliko s je poslednja tačka
         ",\"donja\":" + String(DONJA_GRANICA, 1) +
         ",\"gornja\":" + String(GORNJA_GRANICA, 1) + ",\"t\":[";
  for (int i = 0; i < brojSacuvanih; i++) {
    float v = istorija[(prva + i) % BROJ_TACAKA];
    if (i > 0) json += ',';
    json += isnan(v) ? String("null") : String(v, 2);
  }
  json += "]}";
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
  zbirMinuta += t;                  // za prosek koji ide u istoriju
  brojMerenjaMinuta++;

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
  server.on("/istorija", posaljiIstoriju); // http://adresa/istorija -> tačke za grafik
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

  // Jednom u minutu upiši prosek u istoriju za grafik
  if (millis() - poslednjaTacka >= KORAK_ISTORIJE) {
    poslednjaTacka = millis();
    sacuvajTacku();
  }
}
