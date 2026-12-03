#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include "tajne.h"
#include "telegram.h"
#include "nadzor.h"
#include "vreme.h"
#include "istorija.h"
#include "skladiste.h"
#include <Preferences.h>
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
bool uzbuna = false;                // da li je poslednje merenje van opsega (odlučuje nadzor)
bool lampicaUpaljena = false;
unsigned long poslednjaPromenaLampice = 0;

WebServer server(80);               // web server na portu 80 (običan http://)

const char* IME_UREDJAJA = "inkubator";       // stranica će biti na http://inkubator.local
const unsigned long PAUZA_WIFI = 10000;       // ms: koliko čekamo pre novog pokušaja
const int BROJ_MREZA = sizeof(WIFI_MREZE) / sizeof(WIFI_MREZE[0]);
bool bioPovezan = false;                      // stanje veze pri prošloj proveri
bool skeniram = false;                        // da li upravo tražimo mreže
unsigned long poslednjiPokusajWiFi = 0;

// Tačno vreme stiže sa interneta (NTP) u pozadini, posle povezivanja na WiFi.
// Do tada pločica zna samo koliko je prošlo od paljenja (millis()).
bool vremeStiglo = false;

float poslednjaTemp = DEVICE_DISCONNECTED_C;  // poslednje izmereno, za web stranicu
unsigned long poslednjeMerenje = 0;           // kad smo poslednji put merili (ms)

// Istorija za grafik: jedna tačka u minutu (prosek merenja u tom minutu), za ~25 dana.
// Čuva se na flešu u paketima od 10 tačaka (lib/istorija), pa preživi restart i nestanak struje.
// Pre NTP-a tačke čekaju u RAM-u i dobijaju vreme unazad kad ono stigne.
const unsigned long KORAK_ISTORIJE = 60000;   // ms između dve tačke
LittleFsSkladiste fles;
Istorija istorija(fles);
float zbirMinuta = 0;                         // zbir ispravnih merenja u ovom minutu
int brojMerenjaMinuta = 0;
unsigned long poslednjaTacka = 0;             // kad je upisana poslednja tačka (ms)

// Pravila uzbuna (potvrda, podsetnik, histereza, greška senzora) i ciklus su u lib/nadzor
Nadzor nadzor(DONJA_GRANICA, GORNJA_GRANICA);

// Stanje ciklusa se čuva u NVS-u (Preferences) odmah pri svakoj promeni, pa preživi restart.
Preferences nvs;
// Poruka pri paljenju čeka tačno vreme (da bi znala dan ciklusa), ali najviše ovoliko
const unsigned long CEKANJE_VREMENA = 2UL * 60 * 1000;  // ms
bool pozdravPoslat = false;

// Nestanak struje: dok radi i zna tačno vreme, pločica na svaki minut upiše u NVS „radim“
// (Unix vreme). Pri paljenju nadzor to uporedi sa vremenom paljenja i prepozna period kad
// pločica nije radila (lib/nadzor). Periodi se čuvaju u NVS-u i crtaju na grafiku kao sive zone.
// Upis na minut je ~0,5 miliona upisa godišnje: NVS ih raspoređuje po celoj particiji.
Preferences nvsPrekid;
int64_t poslednjiZivot = 0;           // sačuvano pre ovog paljenja (0 = ne zna se)
const size_t NAJVISE_PREKIDA = 16;    // pamtimo samo poslednje periode
std::vector<Prekid> prekidi;          // od najstarijeg ka najnovijem

void ucitajPrekide() {
  nvsPrekid.begin("prekid", false);
  poslednjiZivot = nvsPrekid.getLong64("ziv", 0);
  if (!nvsPrekid.isKey("lista")) return;
  size_t bajtova = nvsPrekid.getBytesLength("lista");
  if (bajtova % sizeof(Prekid) || bajtova > NAJVISE_PREKIDA * sizeof(Prekid)) return;  // nije naš zapis
  prekidi.resize(bajtova / sizeof(Prekid));
  nvsPrekid.getBytes("lista", prekidi.data(), bajtova);
}

void zapamtiPrekid(const Prekid& p) {
  prekidi.push_back(p);
  if (prekidi.size() > NAJVISE_PREKIDA) prekidi.erase(prekidi.begin());
  nvsPrekid.putBytes("lista", prekidi.data(), prekidi.size() * sizeof(Prekid));
}

// Na svaki minut: „pločica radi u ovom trenutku“ (samo kad se zna tačno vreme)
void javiDaRadim() {
  if (vremeStiglo) nvsPrekid.putLong64("ziv", time(nullptr));
}

// Stranica koju telefon dobije. Sama sebi traži temperaturu i stanje ciklusa na svake 2 s,
// a istoriju na svaki minut.
// Grafik crta sama (SVG), bez spoljnih biblioteka, pa radi i kad mreža nema internet.
const char STRANICA[] PROGMEM = R"HTML(<!doctype html>
<html lang="sr">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<meta name="theme-color" content="#000">
<title>Inkubator</title>
<style>
  * { box-sizing: border-box; }
  body { margin: 0; background: #000; color: #fff; font-family: -apple-system, system-ui, sans-serif;
         -webkit-font-smoothing: antialiased; -webkit-tap-highlight-color: transparent; }
  main { max-width: 560px; margin: 0 auto;
         padding: calc(8px + env(safe-area-inset-top)) calc(16px + env(safe-area-inset-right))
                  calc(24px + env(safe-area-inset-bottom)) calc(16px + env(safe-area-inset-left)); }
  header { display: flex; justify-content: space-between; align-items: center; min-height: 44px; }
  h1 { font-size: 17px; font-weight: 600; margin: 0; }
  h2 { font-size: 17px; font-weight: 600; margin: 0; }
  #veza { font-size: 13px; color: #aeaeb2; display: flex; align-items: center; gap: 6px; }
  .tacka { width: 8px; height: 8px; border-radius: 50%; flex: none; background: #8e8e93; }

  #levo { text-align: center; }
  #vrednost { display: flex; justify-content: center; align-items: flex-start; margin-top: 28px;
              font-size: 84px; font-weight: 700; line-height: 1; letter-spacing: -0.02em;
              font-variant-numeric: tabular-nums; color: #8e8e93; }
  #vrednost small { font-size: .5em; margin: .1em 0 0 .06em; letter-spacing: 0; }
  #pill { display: inline-flex; align-items: center; gap: 8px; margin-top: 16px; padding: 6px 14px;
          background: #1c1c1e; border-radius: 999px; font-size: 15px; }
  #cilj { color: #8e8e93; }
  #poruka { font-size: 17px; margin: 16px 0 0; line-height: 1.35; }
  #ciklus { font-size: 22px; font-weight: 600; margin: 22px 0 0; letter-spacing: -0.01em; }
  #pocni { display: flex; width: 100%; max-width: 320px; margin: 14px auto 0; min-height: 48px;
           align-items: center; justify-content: center; padding: 0 18px;
           background: #4cd964; color: #000; border: 0; border-radius: 14px; cursor: pointer;
           font: 600 17px -apple-system, system-ui, sans-serif; }
  #pocni:active { opacity: 0.8; }
  #pocni:disabled { opacity: 0.55; }

  .kartica { background: #1c1c1e; border-radius: 20px; padding: 16px; margin-top: 28px; }
  .red { display: flex; justify-content: space-between; align-items: center; gap: 8px; flex-wrap: wrap; }
  /* Segmented kontrola: neutralne boje, izabrani segment malo svetliji */
  #periodi { display: flex; margin-left: auto; background: #2c2c2e; border-radius: 9px; padding: 2px; }
  #periodi button { position: relative; background: none; border: 0; color: #fff; cursor: pointer;
                    font: 600 13px -apple-system, system-ui, sans-serif; height: 30px; min-width: 44px;
                    padding: 0 8px; border-radius: 7px; white-space: nowrap; }
  #periodi button::after { content: ''; position: absolute; inset: -7px 0; }  /* dodir od 44 px */
  #periodi button[aria-pressed="true"] { background: #636366; }

  #grafik { position: relative; height: 230px; margin-top: 16px; touch-action: pan-y;
            user-select: none; -webkit-user-select: none; }
  #grafik svg { position: absolute; inset: 0; overflow: visible; }
  #grafik text { font-size: 11px; fill: #8e8e93; font-variant-numeric: tabular-nums; }
  #grafik text.oznaka { fill: #fff; font-weight: 600; }
  #grafik text.rupa { font-size: 10px; }
  #grafik text.ciklus { fill: #ff9f0a; font-size: 10px; font-weight: 600; }
  #tip { position: absolute; top: -4px; left: 0; background: #3a3a3c; border-radius: 8px;
         padding: 5px 9px; font-size: 13px; font-weight: 600; white-space: nowrap;
         font-variant-numeric: tabular-nums; pointer-events: none; }
  #prazno { position: absolute; inset: 0; display: flex; align-items: center; justify-content: center;
            color: #aeaeb2; font-size: 15px; }
  [hidden] { display: none !important; }

  #statistika { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; margin-top: 16px; }
  .stat { background: #2c2c2e; border-radius: 12px; padding: 10px 14px; }
  .stat span { display: block; font-size: 13px; color: #8e8e93; }
  .stat b { display: block; font-size: 20px; font-weight: 600; margin-top: 2px;
            font-variant-numeric: tabular-nums; }

  /* Laptop: dve kolone, levo stanje, desno istorija */
  @media (min-width: 800px) {
    body { background: #111; }
    main { max-width: 1240px; min-height: 100vh; display: grid; align-items: center;
           grid-template-columns: minmax(320px, 1fr) 1.7fr; gap: 56px; padding: 40px 48px; }
    h1 { display: none; }
    header { justify-content: flex-start; }
    #levo { text-align: left; }
    #vrednost { justify-content: flex-start; font-size: 120px; margin-top: 12px; }
    .kartica { margin-top: 0; padding: 24px; border-radius: 24px; }
    #grafik { height: 390px; margin-top: 24px; }
    #statistika { grid-template-columns: repeat(4, 1fr); }
    #pocni { margin-left: 0; margin-right: auto; }
  }
</style>
</head>
<body>
<main>
  <section id="levo">
    <header>
      <h1>Inkubator</h1>
      <div id="veza"><span class="tacka" id="vezaTacka"></span><span id="vezaTekst">Povezujem se…</span></div>
    </header>
    <div id="vrednost"><span id="broj">--,-</span><small>°C</small></div>
    <div id="pill"><span class="tacka" id="pillTacka"></span><b id="pillTekst">Učitavam…</b><span id="cilj"></span></div>
    <p id="poruka">🥚 Pitam piliće kako su...</p>
    <p id="ciklus" role="status" hidden></p>
    <button type="button" id="pocni" hidden>▶️ Počni ciklus</button>
  </section>

  <section class="kartica">
    <div class="red">
      <h2>Istorija</h2>
      <div id="periodi" role="group" aria-label="Period">
        <button data-period="24h" aria-pressed="true">24 h</button>
        <button data-period="7d" aria-pressed="false">7 dana</button>
        <button data-period="ciklus" aria-pressed="false">Ceo ciklus</button>
      </div>
    </div>
    <div id="grafik">
      <svg id="svg"></svg>
      <div id="tip" hidden></div>
      <div id="prazno">Učitavam istoriju…</div>
    </div>
    <div id="statistika">
      <div class="stat"><span>U opsegu</span><b id="sUOpsegu">–</b></div>
      <div class="stat"><span>Van opsega</span><b id="sVan">–</b></div>
      <div class="stat"><span id="sMinNaslov">Min</span><b id="sMin">–</b></div>
      <div class="stat"><span id="sMaxNaslov">Max</span><b id="sMax">–</b></div>
    </div>
  </section>
</main>
<script>
const BOJA = { plava: '#4da3ff', zelena: '#4cd964', crvena: '#ff453a',
               siva: '#8e8e93', narandzasta: '#ff9f0a' };
const ZASTAREO = 60000;          // ms bez novog očitavanja: podatak smatramo starim

// Granice opsega stižu sa pločice (DONJA_GRANICA / GORNJA_GRANICA u main.cpp),
// pa se menjaju samo na jednom mestu.
let LO = null, HI = null;

const $ = id => document.getElementById(id);
const zarez = v => v.toFixed(1).replace('.', ',');                 // 20.34 -> "20,3"
const kratko = v => Number.isInteger(v) ? String(v) : zarez(v);    // 19 -> "19", 37.5 -> "37,5"
const dvocifreno = n => String(n).padStart(2, '0');
const hhmm = t => { const d = new Date(t); return dvocifreno(d.getHours()) + ':' + dvocifreno(d.getMinutes()); };
const datum = t => { const d = new Date(t); return d.getDate() + '.' + (d.getMonth() + 1) + '.'; };
let dugacak = false;   // period duži od dana: oznake dobijaju datum
const kad = t => dugacak ? datum(t) + ' ' + hhmm(t) : hhmm(t);
const zona = v => v < LO ? 'plava' : v > HI ? 'crvena' : 'zelena';

// 45 s -> "45 s", 300 s -> "5 min", 5520 s -> "1 h 32 min"
function trajanje(ms) {
  const s = Math.floor(ms / 1000);
  if (s < 60) return s + ' s';
  const min = Math.floor(s / 60);
  if (min < 60) return min + ' min';
  return Math.floor(min / 60) + ' h' + (min % 60 ? ' ' + (min % 60) + ' min' : '');
}

// fetch koji odustaje posle 5 s, da stranica ne visi kad pločica ne odgovara.
// method je POST za „Počni“; inače GET.
async function uzmi(url, method) {
  const prekid = new AbortController();
  const tajmer = setTimeout(() => prekid.abort(), 5000);
  try {
    const r = await fetch(url, { method: method || 'GET', signal: prekid.signal, cache: 'no-store' });
    return await r.json();
  } finally { clearTimeout(tajmer); }
}

// ---------- Trenutna temperatura ----------
let temp = null;         // poslednji odgovor sa /temp
let stigao = 0;          // kad je stigao (ms, sat telefona)
let pokusano = false;    // da li je prvi pokušaj završen
let ucitavam = false;
let bioStar = false;
let verzija = 0;         // raste kad „Počni“ stigne pre /temp, da stari odgovor ne vrati dugme

async function osvezi() {
  if (ucitavam) return;                   // prethodni zahtev još traje
  ucitavam = true;
  const naPocetku = verzija;
  try {
    const novo = await uzmi('/temp');
    if (naPocetku === verzija) {          // „Počni“ je u međuvremenu već osvežio stanje
      temp = novo;
      stigao = Date.now();
      if (!temp.greska) { LO = temp.donja; HI = temp.gornja; }
    }
  } catch (e) {}
  ucitavam = false;
  if (naPocetku !== verzija) return;
  pokusano = true;
  prikazi();
  crtaj();
}

function svez() { return stigao && Date.now() - stigao <= ZASTAREO; }

// Ispisuje stanje; zove se posle svakog zahteva i na svaku sekundu (zbog "pre N s")
function prikazi() {
  const pre = trajanje(Date.now() - stigao);
  let boja, broj = '--,-', pill, poruka, vezaBoja, veza;

  if (!svez()) {
    boja = BOJA.siva; vezaBoja = BOJA.narandzasta;
    if (temp && !temp.greska) broj = zarez(temp.t);           // stara vrednost, ali siva
    veza = stigao ? 'Nema veze · pre ' + pre : pokusano ? 'Nema veze' : 'Povezujem se…';
    pill = stigao ? 'Podatak star ' + pre : 'Nema podataka';
    poruka = pokusano ? 'Proverite napajanje i Wi-Fi mikrokontrolera.' : '🥚 Pitam piliće kako su...';
    if (!pokusano) vezaBoja = BOJA.siva;
    bioStar = pokusano;
  } else if (temp.greska) {
    boja = BOJA.siva; vezaBoja = BOJA.narandzasta;
    veza = 'Senzor ne radi · pre ' + pre;
    pill = 'Senzor se ne javlja';
    poruka = '🙈 Termometar se sakrio, proveri žice!';
  } else {
    const t = temp.t, z = zona(t);
    boja = BOJA[z];
    vezaBoja = BOJA.zelena;
    broj = zarez(t);
    veza = 'Uživo · pre ' + pre;
    if (z === 'plava') {
      pill = zarez(Math.max(0.1, LO - t)) + '° ispod opsega';
      poruka = '🐧 Pilići polako postaju pingvini! Ugrejte ih brzo! ❄️';
    } else if (z === 'crvena') {
      pill = zarez(Math.max(0.1, t - HI)) + '° iznad opsega';
      poruka = '🔥🍳 Upomoć, pilići se kuvaju! Spremaju se za čorbu! 🔥';
    } else {
      pill = 'U opsegu';
      poruka = '🐣💛 Temperatura je taman, vaši pilići su srećni!';
    }
    if (bioStar) { bioStar = false; ucitajIstoriju(); }       // veza se vratila: osveži grafik
  }

  $('broj').textContent = broj;
  $('vrednost').style.color = boja;
  $('pillTacka').style.background = boja;
  $('pillTekst').textContent = pill;
  $('cilj').textContent = LO !== null ? '· cilj ' + kratko(LO) + '–' + kratko(HI) + ' °C' : '';
  $('poruka').textContent = poruka;
  $('vezaTacka').style.background = vezaBoja;
  $('vezaTekst').textContent = veza;
  prikaziCiklus();
}

// Stanje ciklusa stiže uz temperaturu. Dugme samo dok ciklus ne traje i veza je sveža.
function prikaziCiklus() {
  const el = $('ciklus');
  if (!temp || temp.ciklus == null) {
    el.hidden = true;
    $('pocni').hidden = true;
    return;
  }
  el.hidden = false;
  el.textContent = temp.ciklus;
  el.style.color = svez() ? '#fff' : BOJA.siva;
  $('pocni').hidden = !(svez() && temp.pocni);
}

// ---------- Istorija ----------
let ist = null;          // poslednji odgovor sa /istorija
let ucitano = 0;         // kad smo ga dobili
let period = '24h';      // 24h, 7d ili ciklus: pločica za taj period sabira tačke
let zahtevIstorije = 0;  // da sporiji odgovor ne pregazi noviji period
let geo = null;          // tačke i razmera poslednjeg crteža, za crosshair
let kurzorX = null;      // gde je prst/miš na grafiku (px), ili null

async function ucitajIstoriju() {
  const moj = ++zahtevIstorije;
  try {
    const novo = await uzmi('/istorija?period=' + period);
    if (moj !== zahtevIstorije) return;
    ist = novo;
    ucitano = Date.now();
    LO = ist.donja; HI = ist.gornja;
    crtaj();
  } catch (e) {
    if (moj !== zahtevIstorije) return;
    if (!ist) $('prazno').textContent = 'Istorija trenutno nije dostupna';
  }
}

// Min/max/procenat za izabrani period; vraća tačke sa najmanjom i najvećom vrednošću
function statistika(sirove, korak) {
  if (!sirove.length) {
    ['sUOpsegu', 'sVan', 'sMin', 'sMax'].forEach(id => $(id).textContent = '–');
    $('sMinNaslov').textContent = 'Min'; $('sMaxNaslov').textContent = 'Max';
    return {};
  }
  let uOpsegu = 0, mn = sirove[0], mx = sirove[0];
  for (const p of sirove) {
    if (p.v >= LO && p.v <= HI) uOpsegu++;
    if (p.v < mn.v) mn = p;
    if (p.v > mx.v) mx = p;
  }
  $('sUOpsegu').textContent = Math.round(uOpsegu / sirove.length * 100) + ' %';
  const van = (sirove.length - uOpsegu) * korak;
  $('sVan').textContent = van ? trajanje(van) : '0 min';
  $('sMinNaslov').textContent = 'Min · ' + kad(mn.t);
  $('sMaxNaslov').textContent = 'Max · ' + kad(mx.t);
  $('sMin').textContent = zarez(mn.v) + ' °C';
  $('sMax').textContent = zarez(mx.v) + ' °C';
  return { mn, mx };
}

function crtaj() {
  const okvir = $('grafik'), svg = $('svg');
  const W = okvir.clientWidth, H = okvir.clientHeight;
  if (!ist || !W || LO === null) return;

  // 1) Tačke koje je pločica poslala za izabrani period. Na razmaku su od tačno jednog koraka
  //    (1 min, 10 min ili 1 h), pa je dovoljno vreme poslednje. Ako pločica zna tačno vreme
  //    (NTP), šalje ga; ako ne zna, računamo unazad od trenutka kad je istorija stigla.
  const korak = ist.korak * 1000, sad = Date.now(), n = ist.t.length;
  const poslednja = ist.vreme ? ist.vreme * 1000 : ucitano - ist.starost * 1000;
  const sirove = [];
  for (let i = 0; i < n; i++) {
    if (ist.t[i] !== null) sirove.push({ t: poslednja - (n - 1 - i) * korak, v: ist.t[i] });
  }
  dugacak = sirove.length > 1 && poslednja - sirove[0].t > 26 * 3600000;
  const { mn, mx } = statistika(sirove, korak);

  $('prazno').textContent = 'Prva tačka stiže za minut 🐣';
  $('prazno').hidden = sirove.length > 0;
  if (!sirove.length) { svg.innerHTML = ''; geo = null; sakrijKurzor(); return; }

  // 2) Za 24 h (tačka po minutu) spajamo po 5 minuta: linija je prosek, a traka iza nje min i max,
  //    da se kratki skokovi ne izgube. Duže periode pločica već sabere.
  const blok = ist.korak === 60 && sirove.length > 400 ? 5 * 60000 : korak;
  let tacke = sirove;
  if (blok > korak) {
    const grupe = new Map();
    for (const p of sirove) {
      const k = Math.floor(p.t / blok);
      if (!grupe.has(k)) grupe.set(k, { zt: 0, zv: 0, n: 0, min: Infinity, max: -Infinity });
      const g = grupe.get(k);
      g.zt += p.t; g.zv += p.v; g.n++;
      g.min = Math.min(g.min, p.v); g.max = Math.max(g.max, p.v);
    }
    tacke = [...grupe.values()].map(g => ({ t: g.zt / g.n, v: g.zv / g.n, min: g.min, max: g.max }));
  }

  // 3) Trenutna vrednost je poslednja tačka linije
  const uzivo = svez() && !temp.greska;
  if (uzivo) tacke = [...tacke, { t: stigao, v: temp.t }];

  // 4) Prazan korak (rupa ili greška senzora) prekida liniju, da se ne povuče lažna temperatura
  const segmenti = [[]], rupe = [];
  tacke.forEach((p, i) => {
    if (i && p.t - tacke[i - 1].t > blok + korak / 2) { segmenti.push([]); rupe.push([tacke[i - 1].t, p.t]); }
    segmenti[segmenti.length - 1].push(p);
  });

  // 5) Razmera: Y obuhvata podatke i ceo opseg, X od prve tačke (ceo ciklus: od „Počni“)
  let dMin = Infinity, dMax = -Infinity;
  for (const p of tacke) { dMin = Math.min(dMin, p.min ?? p.v); dMax = Math.max(dMax, p.max ?? p.v); }
  const yLo = Math.floor(Math.min(dMin, LO) - 0.3), yHi = Math.ceil(Math.max(dMax, HI) + 0.3);
  const korakY = yHi - yLo > 6 ? 2 : 1;
  const t1 = sad;
  const prozorOd = ist.od ? ist.od * 1000 : tacke[0].t;
  let t0 = tacke[0].t;
  // Oznaka „Počni“ i siva zona na početku perioda, i kad pre prve temperature nema tačke
  if (ist.pocetak) {
    const ct = ist.pocetak * 1000;
    if (ct >= prozorOd && ct <= t1) t0 = Math.min(t0, ct);
  }
  for (const p of ist.prekidi || []) {
    const a = p.od * 1000, b = p.do * 1000;
    if (b > prozorOd && a < t1) t0 = Math.min(t0, Math.max(a, prozorOd));
  }
  t0 = Math.min(t0, t1 - 5 * 60000);
  const L = 28, R = 10, T = 18, B = 24;                 // margine za oznake
  const x = t => L + (t - t0) / (t1 - t0) * (W - L - R);
  const y = v => T + (yHi - v) / (yHi - yLo) * (H - T - B);
  const f = v => v.toFixed(1);
  const yH = y(HI), yL = y(LO);
  let s = '';

  // Isečci za tri zone: ista linija se crta 3 puta, svaki put vidljiv samo deo u svojoj zoni
  s += `<defs><clipPath id="zGore"><rect x="0" y="-50" width="${W}" height="${f(yH + 50)}"/></clipPath>` +
       `<clipPath id="zSredina"><rect x="0" y="${f(yH)}" width="${W}" height="${f(yL - yH)}"/></clipPath>` +
       `<clipPath id="zDole"><rect x="0" y="${f(yL)}" width="${W}" height="${f(H - yL + 50)}"/></clipPath></defs>`;

  // Horizontalne linije i stepeni levo
  for (let v = yLo; v <= yHi; v += korakY) {
    s += `<line x1="${L}" x2="${W - R}" y1="${f(y(v))}" y2="${f(y(v))}" stroke="#2c2c2e"/>` +
         `<text x="${L - 8}" y="${f(y(v))}" dy=".35em" text-anchor="end">${v}</text>`;
  }

  // Dozvoljeni opseg: blaga ispuna i isprekidane granice
  s += `<rect x="${L}" y="${f(yH)}" width="${W - L - R}" height="${f(yL - yH)}" fill="rgba(76,217,100,0.07)"/>`;
  for (const yy of [yH, yL]) {
    s += `<line x1="${L}" x2="${W - R}" y1="${f(yy)}" y2="${f(yy)}" stroke="rgba(76,217,100,0.55)" stroke-dasharray="3 4"/>`;
  }

  // Periodi kad pločica nije radila (sa pločice, preživljavaju restart): siva zona
  // sa uzrokom, početkom, krajem i trajanjem
  const zone = [];
  let krajOznake = -Infinity;           // da se oznake susednih zona ne preklope
  for (const p of ist.prekidi || []) {
    const a = p.od * 1000, b = p.do * 1000;
    if (b <= t0 || a >= t1) continue;
    const xa = Math.max(x(a), L), xb = Math.max(Math.min(x(b), W - R), xa + 2);
    const min = Math.round((b - a) / 60000);
    const istiDan = new Date(a).toDateString() === new Date(b).toDateString();
    const odDo = !dugacak ? hhmm(a) + '–' + hhmm(b)
      : datum(a) + ' ' + hhmm(a) + '–' + (istiDan ? '' : datum(b) + ' ') + hhmm(b);
    const tekst = (p.bezStruje ? '⚡ bez struje ' : '🔄 restart ') + odDo +
                  ' · ' + trajanje(min * 60000);
    zone.push({ a, b, xa, xb, tekst });
    s += `<rect x="${f(xa)}" y="${T}" width="${f(xb - xa)}" height="${H - T - B}" fill="rgba(142,142,147,0.28)"/>`;
    const sirina = tekst.length * 5.5, sredina = (xa + xb) / 2;
    const ox = Math.min(Math.max(sredina, L + sirina / 2), W - R - sirina / 2);
    if (ox - sirina / 2 < krajOznake + 6) continue;
    krajOznake = ox + sirina / 2;
    s += `<text class="rupa" x="${f(ox)}" y="${T + 12}" text-anchor="middle">${tekst}</text>`;
  }

  // Periodi bez signala (osim onih za koje se zna da pločica nije radila)
  for (const [a, b] of rupe) {
    if (zone.some(z => a < z.b && b > z.a)) continue;
    const xa = x(a), xb = x(b);
    s += `<rect x="${f(xa)}" y="${T}" width="${f(xb - xa)}" height="${H - T - B}" fill="rgba(255,255,255,0.06)"/>`;
    if (xb - xa > 64) s += `<text class="rupa" x="${f((xa + xb) / 2)}" y="${T + 12}" text-anchor="middle">bez signala</text>`;
  }

  // Vreme dole: sati za jedan dan, datumi kad period traje duže. Poravnato na lokalni sat.
  const raspon = t1 - t0;
  // Na uskom ekranu ređe crtice, da se sati ne preklope
  let kx = raspon > 36 * 3600000 ? 24 * 3600000 : raspon > 12 * 3600000 ? 6 * 3600000 : 60 * 60000;
  while (kx < raspon && raspon / kx * 48 > W - L - R) kx *= 2;
  const pomak = new Date().getTimezoneOffset() * 60000;
  for (let t = Math.ceil((t0 - pomak) / kx) * kx + pomak; t <= t1; t += kx) {
    const xx = x(t);
    const sidro = xx < L + 18 ? 'start' : xx > W - R - 18 ? 'end' : 'middle';
    const natpis = dugacak ? datum(t) : hhmm(t);
    s += `<text x="${f(xx)}" y="${H - 6}" text-anchor="${sidro}">${natpis}</text>`;
  }

  // Početak ciklusa, u svakom periodu u kom se vidi
  if (ist.pocetak) {
    const ct = ist.pocetak * 1000;
    if (ct >= t0 && ct <= t1) {
      const xx = x(ct);
      const levo = xx > W * 0.72;
      s += `<line x1="${f(xx)}" x2="${f(xx)}" y1="${T}" y2="${H - B}" stroke="#ff9f0a" stroke-dasharray="2 3"/>` +
           `<text class="ciklus" x="${f(xx + (levo ? -4 : 4))}" y="${H - B - 4}"` +
           ` text-anchor="${levo ? 'end' : 'start'}">▶ ciklus</text>`;
    }
  }

  // Traka min/max iza linije (samo kad su tačke spojene)
  if (blok > korak) {
    for (const sg of segmenti) {
      const g = sg.filter(p => p.min !== undefined);
      if (g.length < 2) continue;
      const tt = g.map(p => f(x(p.t)) + ',' + f(y(p.max)))
                  .concat(g.slice().reverse().map(p => f(x(p.t)) + ',' + f(y(p.min))));
      s += `<polygon points="${tt.join(' ')}" fill="rgba(255,255,255,0.07)"/>`;
    }
  }

  // Linija u bojama zona
  const d = segmenti.map(sg => 'M' + sg.map(p => f(x(p.t)) + ',' + f(y(p.v))).join('L') +
                               (sg.length === 1 ? 'h0.01' : '')).join('');
  for (const [isecak, boja] of [['zGore', BOJA.crvena], ['zSredina', BOJA.zelena], ['zDole', BOJA.plava]]) {
    s += `<path d="${d}" clip-path="url(#${isecak})" stroke="${boja}" stroke-width="2" fill="none"` +
         ` stroke-linejoin="round" stroke-linecap="round"/>`;
  }

  // Oznake najniže i najviše tačke
  function oznaka(p, gore) {
    const cx = x(p.t), cy = y(p.v);
    const krug = `<circle cx="${f(cx)}" cy="${f(cy)}" r="3.5" fill="#1c1c1e" stroke="#fff" stroke-width="1.5"/>`;
    const tekst = `${zarez(p.v)}°</text>`;
    if (gore ? cy - T < 14 : H - B - cy < 16) {          // nema mesta iznad/ispod: piši sa strane
      const levo = cx > W / 2;
      return krug + `<text class="oznaka" x="${f(cx + (levo ? -8 : 8))}" y="${f(cy)}" dy=".35em"` +
                    ` text-anchor="${levo ? 'end' : 'start'}">` + tekst;
    }
    const tx = Math.min(Math.max(cx, L + 16), W - R - 16);
    return krug + `<text class="oznaka" x="${f(tx)}" y="${f(gore ? cy - 8 : cy + 16)}" text-anchor="middle">` + tekst;
  }
  if (sirove.length > 1 && mx.v > mn.v) s += oznaka(mx, true) + oznaka(mn, false);

  // Trenutna vrednost: tačka sa providnim krugom
  if (uzivo) {
    const p = tacke[tacke.length - 1], boja = BOJA[zona(p.v)];
    s += `<circle cx="${f(x(p.t))}" cy="${f(y(p.v))}" r="8" fill="${boja}" opacity=".3"/>` +
         `<circle cx="${f(x(p.t))}" cy="${f(y(p.v))}" r="4" fill="${boja}"/>`;
  }

  // Crosshair (sakriven dok se ne pređe preko grafika)
  s += `<g id="kurzor" visibility="hidden"><line id="kLinija" y1="${T}" y2="${H - B}" stroke="#8e8e93"/>` +
       `<circle id="kTacka" r="4.5" stroke="#1c1c1e" stroke-width="2"/></g>`;

  svg.setAttribute('viewBox', `0 0 ${W} ${H}`);
  svg.setAttribute('width', W);
  svg.setAttribute('height', H);
  svg.innerHTML = s;
  geo = { tacke, x, y, W, zone };
  if (kurzorX !== null) pokaziKurzor();
}

// ---------- Crosshair ----------
function pokaziKurzor() {
  if (!geo) return;
  const { tacke, x, y, W, zone } = geo;
  // Preko sive zone: šta se desilo (zona može biti uska, pa je oznaka tu i na dodir)
  const z = zone.find(z => kurzorX >= z.xa - 4 && kurzorX <= z.xb + 4);
  if (z) {
    const cx = (z.xa + z.xb) / 2;
    $('kLinija').setAttribute('x1', cx); $('kLinija').setAttribute('x2', cx);
    $('kTacka').setAttribute('visibility', 'hidden');
    $('kurzor').setAttribute('visibility', 'visible');
    pokaziTip(z.tekst, cx, W);
    return;
  }
  $('kTacka').removeAttribute('visibility');
  let p = tacke[0];
  for (const q of tacke) if (Math.abs(x(q.t) - kurzorX) < Math.abs(x(p.t) - kurzorX)) p = q;
  const cx = x(p.t), cy = y(p.v);
  $('kLinija').setAttribute('x1', cx); $('kLinija').setAttribute('x2', cx);
  $('kTacka').setAttribute('cx', cx); $('kTacka').setAttribute('cy', cy);
  $('kTacka').setAttribute('fill', BOJA[zona(p.v)]);
  $('kurzor').setAttribute('visibility', 'visible');
  pokaziTip(kad(p.t) + ' · ' + zarez(p.v) + ' °C', cx, W);
}
// Oblačić iznad grafika, centriran na x, a da ne izađe van ivica
function pokaziTip(tekst, x, W) {
  const tip = $('tip');
  tip.textContent = tekst;
  tip.hidden = false;
  tip.style.left = Math.max(0, Math.min(W - tip.offsetWidth, x - tip.offsetWidth / 2)) + 'px';
}
function sakrijKurzor() {
  kurzorX = null;
  $('tip').hidden = true;
  if ($('kurzor')) $('kurzor').setAttribute('visibility', 'hidden');
}
function pomeren(e) {
  kurzorX = e.clientX - $('grafik').getBoundingClientRect().left;
  pokaziKurzor();
}
$('grafik').addEventListener('pointermove', pomeren);
$('grafik').addEventListener('pointerdown', pomeren);
$('grafik').addEventListener('pointerleave', sakrijKurzor);
$('grafik').addEventListener('pointercancel', sakrijKurzor);   // počeo je skrol stranice

// ---------- Izbor perioda ----------
document.querySelectorAll('#periodi button').forEach(b => b.onclick = () => {
  if (b.dataset.period === period) return;
  document.querySelectorAll('#periodi button').forEach(d => d.setAttribute('aria-pressed', d === b));
  period = b.dataset.period;
  ucitajIstoriju();
});

new ResizeObserver(() => crtaj()).observe($('grafik'));   // ponovo nacrtaj kad se promeni širina

let saljemPocni = false;
$('pocni').onclick = async () => {
  if (saljemPocni || !svez() || !temp || !temp.pocni) return;
  saljemPocni = true;
  $('pocni').disabled = true;
  try {
    const s = await uzmi('/pocni', 'POST');
    if (temp && s && s.ciklus != null) {
      verzija++;
      temp.ciklus = s.ciklus;
      temp.pocni = s.pocni;
      stigao = Date.now();
      ucitajIstoriju();  // oznaka početka ciklusa odmah, ne tek na sledeći minut
    }
  } catch (e) {}
  saljemPocni = false;
  $('pocni').disabled = false;
  prikazi();
};

osvezi();
setInterval(osvezi, 2000);
setInterval(prikazi, 1000);
ucitajIstoriju();
setInterval(ucitajIstoriju, 60000);
</script>
</body>
</html>)HTML";

void posaljiStranicu() {
  server.send_P(200, "text/html; charset=utf-8", STRANICA);
}

// Stanje ciklusa za stranicu: kratak tekst i da li sme da se vidi dugme „Počni“.
// Dugme sme samo dok ciklus ne traje. Završavanje ciklusa na webu ne postoji.
String jsonCiklusa() {
  String s = "\"ciklus\":\"" + String(nadzor.prikaz(time(nullptr)).c_str()) + "\"";
  s += ",\"pocni\":";
  s += nadzor.ciklus().traje() ? "false" : "true";
  return s;
}

void posaljiTemperaturu() {
  String json;
  if (poslednjaTemp == DEVICE_DISCONNECTED_C) {
    json = "{\"greska\":true," + jsonCiklusa() + "}";
  } else {
    json = "{\"t\":" + String(poslednjaTemp, 2) +
           ",\"donja\":" + String(DONJA_GRANICA, 1) +
           ",\"gornja\":" + String(GORNJA_GRANICA, 1) +
           "," + jsonCiklusa() + "}";
  }
  server.send(200, "application/json", json);
}

// Upiši prosek proteklog minuta u istoriju (ili "rupu" ako senzor nije radio)
void sacuvajTacku() {
  float tacka = brojMerenjaMinuta > 0 ? zbirMinuta / brojMerenjaMinuta : NAN;
  istorija.tacka(millis(), time(nullptr), tacka);
  javiDaRadim();
  zbirMinuta = 0;
  brojMerenjaMinuta = 0;
}

// http://adresa/istorija?period=24h|7d|ciklus
//   Tačke od najstarije ka najnovijoj. Duži period pločica sama sabere (10 min ili 1 h),
//   tako da odgovor ima najviše ~1440 tačaka.
//   korak   s između dve tačke (60, 600 ili 3600)
//   starost pre koliko s je upisana poslednja tačka
//   vreme   kada je upisana poslednja tačka (Unix sekunde, UTC); nema ga dok NTP ne stigne,
//           a posle restarta ga ima odmah za istoriju sačuvanu na flešu
//   od      početak traženog prozora (Unix s), i kad su vodeće rupe odsečene sa liste tačaka
//   pocetak Unix vreme „Počni“ (ili samostalnog početka), dok ciklus traje; grafik crta oznaku
//   prekidi periodi kad pločica nije radila, od najstarijeg: {od, do (Unix s), bezStruje
//           (true = nestanak struje, false = restart)}; sa fleša, pa su tu i posle restarta
//   t       temperature, null gde senzor ili pločica nije radila (rupa ne ulazi u prosek)
void posaljiIstoriju() {
  const Ciklus& c = nadzor.ciklus();
  int64_t pocetakCiklusa = c.poceo ? c.poceo : c.pocetak;
  String period = server.arg("period");
  uint32_t odMinuta = 0;
  uint32_t minuta = 24 * 60;
  if (period == "7d") {
    minuta = 7 * 24 * 60;
  } else if (period == "ciklus") {
    // Od „Počni“. Bez ciklusa, ili dok vreme nije poznato: poslednjih ~25 dana sa fleša.
    minuta = Istorija::CUVA_MINUTA;
    if (c.traje() && vremeJePoznato((time_t)pocetakCiklusa)) {
      odMinuta = (uint32_t)(pocetakCiklusa / 60);
      minuta = 0;
    }
  }
  Prozor pr = istorija.zaGrafik(odMinuta, minuta);
  unsigned long starost = 0;
  if (!pr.imaVreme) starost = (millis() - pr.ms) / 1000;
  else if (vremeStiglo && time(nullptr) > pr.vreme) starost = time(nullptr) - pr.vreme;
  String json;
  json.reserve(pr.t.size() * 8 + 800);
  json = "{\"korak\":" + String(pr.korakMinuta * 60) +
         ",\"starost\":" + String(starost) +
         ",\"donja\":" + String(DONJA_GRANICA, 1) +
         ",\"gornja\":" + String(GORNJA_GRANICA, 1);
  if (pr.imaVreme) json += ",\"vreme\":" + String((unsigned long)pr.vreme);
  if (pr.od) json += ",\"od\":" + String((unsigned long)pr.od);
  if (c.traje() && vremeJePoznato((time_t)pocetakCiklusa))
    json += ",\"pocetak\":" + String((unsigned long)pocetakCiklusa);
  json += ",\"prekidi\":[";
  for (size_t i = 0; i < prekidi.size(); i++) {
    if (i > 0) json += ',';
    json += "{\"od\":" + String((unsigned long)prekidi[i].od) +
            ",\"do\":" + String((unsigned long)prekidi[i].do_) +
            ",\"bezStruje\":" + (prekidi[i].bezStruje ? "true" : "false") + "}";
  }
  json += "],\"t\":[";
  for (size_t i = 0; i < pr.t.size(); i++) {
    float v = pr.t[i];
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
    Serial.println("Greska: senzor se ne javlja (-127). Proveri zice i otpornik.");
    return;
  }

  // 85,0 je početna vrednost u senzoru: pročitamo je kad merenje nije završeno
  // (kratak prekid napajanja, labav spoj). To nije prava temperatura.
  if (t == 85.0) {
    poslednjaTemp = DEVICE_DISCONNECTED_C;  // ostatak programa to vidi kao "nema senzora"
    Serial.println("Greska: senzor je vratio 85 (nije stigao da izmeri). Proveri spojeve i napajanje senzora.");
    return;
  }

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

// Stanje ciklusa u NVS: prvo početak, pa faza. Ako struja nestane između dva upisa,
// ostaje stara faza (npr. zagrevanje sa novim početkom), a ne aktivan ciklus sa pogrešnim danom.
void sacuvajCiklus() {
  const Ciklus& c = nadzor.ciklus();
  nvs.putLong64("pocetak", c.pocetak);
  nvs.putLong64("poceo", c.poceo);  // trenutak „Počni“: grafik crta ceo ciklus odavde
  nvs.putUChar("faza", (uint8_t)c.faza);
  nvs.remove("aktivan");  // stari zapis (pre zagrevanja): faza ga zamenjuje
  // Oznake „već poslato“: da se predlozi i podsetnici ne ponove posle restarta
  nvs.putBool("predlog", c.predlozeno);
  nvs.putBool("pitanoHladno", c.pitanoHladno);
  nvs.putUChar("podsetnik", c.podsetnikDan);
}

void ucitajCiklus() {
  nvs.begin("ciklus", false);
  Ciklus c;
  c.pocetak = nvs.getLong64("pocetak", 0);
  c.poceo = nvs.getLong64("poceo", 0);  // 0 na pločici koja još nije čuvala ovaj trenutak
  // Ciklus sačuvan pre nego što je postojalo zagrevanje ima samo „aktivan“
  uint8_t staraFaza = (uint8_t)(nvs.getBool("aktivan", false) ? Faza::AKTIVAN : Faza::NEMA_CIKLUSA);
  uint8_t faza = nvs.getUChar("faza", staraFaza);
  c.faza = faza <= (uint8_t)Faza::AKTIVAN ? (Faza)faza : Faza::NEMA_CIKLUSA;
  c.predlozeno = nvs.getBool("predlog", false);
  c.pitanoHladno = nvs.getBool("pitanoHladno", false);
  c.podsetnikDan = nvs.getUChar("podsetnik", 0);
  nadzor.obnovi(c);
  Serial.println(c.faza == Faza::AKTIVAN      ? "Ciklus: aktivan"
                 : c.faza == Faza::ZAGREVANJE ? "Ciklus: zagrevanje"
                                              : "Ciklus: nema ga");
}

void posalji(const Odgovor& o) { posaljiTelegram(o.tekst.c_str(), o.dugmad); }

// POST /pocni: ista akcija korisnika kao Telegram dugme „▶️ Počni ciklus“.
// Samo uključuje nadzor. Ponovljen poziv dok ciklus traje ne menja stanje,
// a potvrda (ili „već traje“) ide na Telegram, kao i sa dugmeta.
void pocniCiklus() {
  Odgovor o = nadzor.akcija(Akcija::POCNI, time(nullptr));
  if (o.promena) sacuvajCiklus();
  posalji(o);
  server.send(200, "application/json", "{" + jsonCiklusa() + "}");
}

// Komande i dugmad iz Telegrama (vlasnikov chat; ostalo je odbacio telegram.cpp)
void obradiKomande() {
  Komanda k;
  while (uzmiKomandu(k)) {
    time_t sad = time(nullptr);
    switch (k) {
      case Komanda::TEMP:
        posaljiTelegram(String(nadzor.temp(sad, poslednjaTemp).c_str()) +
                        "\nGrafik: http://" + IME_UREDJAJA + ".local");
        break;
      case Komanda::STATUS:
        posalji(nadzor.status(sad, poslednjaTemp));
        break;
      case Komanda::POCNI:
      case Komanda::ZAVRSI:
      case Komanda::NASTAVI: {
        Akcija a = k == Komanda::POCNI    ? Akcija::POCNI
                   : k == Komanda::ZAVRSI ? Akcija::ZAVRSI
                                          : Akcija::NASTAVI;
        Odgovor o = nadzor.akcija(a, sad);
        if (o.promena) sacuvajCiklus();
        posalji(o);
        break;
      }
    }
  }
}

// Poruka pri paljenju, kad stigne tačno vreme (ili posle CEKANJE_VREMENA bez njega).
// Uz nju i period kad pločica nije radila, ako ga je bilo.
void pozdravi() {
  if (pozdravPoslat || (!vremeStiglo && millis() < CEKANJE_VREMENA)) return;
  pozdravPoslat = true;
  time_t sad = time(nullptr);
  // Kad se struja vraća neravnomerno, ESP32 umesto POWERON često javi BROWNOUT (napon je pao)
  esp_reset_reason_t razlog = esp_reset_reason();
  bool ukljucenje = razlog == ESP_RST_POWERON || razlog == ESP_RST_BROWNOUT;
  Pozdrav p = nadzor.paljenje(sad, millis(), ukljucenje, poslednjiZivot);
  if (p.imaPrekid) {
    zapamtiPrekid(p.prekid);
  } else if (!vremeJePoznato(sad)) {
    // Bez NTP-a se ne zna koliko je pločica stajala. Stari znak života se briše: dok vreme
    // ne stigne, ovo paljenje ga ne obnavlja, pa bi sledeće paljenje videlo lažan period.
    nvsPrekid.remove("ziv");
  }
  posalji(p.poruka);
}

// Zove se posle svakog merenja: nadzor odlučuje o lampici i šta šaljemo na Telegram
void proveriUzbunu(float t) {
  Odluka odluka = nadzor.merenje(millis(), time(nullptr), t);
  uzbuna = odluka.uzbuna;
  if (odluka.promena) sacuvajCiklus();  // faza, početak dana 1 ili oznaka „već poslato“
  for (const std::string& poruka : odluka.poruke) posaljiTelegram(poruka.c_str());
  for (const Odgovor& pitanje : odluka.pitanja) posalji(pitanje);  // predlog, pitanje, podsetnik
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

// Javi u Serial kad tačno vreme prvi put stigne sa interneta
void proveriVreme() {
  if (vremeStiglo || !vremeJePoznato(time(nullptr))) return;
  vremeStiglo = true;
  Serial.print("Vreme: ");
  Serial.print(lokalnoVreme(time(nullptr)).c_str());
  Serial.println(" (Beograd, sa interneta)");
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
    // Tačno vreme: zahtev ide u pozadini i ne čeka odgovor; sat se posle sam osvežava
    configTzTime(ZONA_BEOGRAD, "pool.ntp.org", "time.google.com");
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

  fles.pokreni();                   // istorija sa fleša: grafik nastavlja gde je stao
  istorija.ucitaj();
  ucitajCiklus();                   // da li ciklus traje i od kada
  ucitajPrekide();                  // kad je pločica poslednji put radila i raniji periodi

  WiFi.mode(WIFI_STA);              // STA = klijent, kao telefon
  WiFi.setHostname(IME_UREDJAJA);   // ime koje se vidi i u ruteru
  pokreniPretragu();

  server.on("/", posaljiStranicu);         // http://adresa/      -> stranica
  server.on("/temp", posaljiTemperaturu);  // temperatura i stanje ciklusa, na 2 s
  server.on("/istorija", posaljiIstoriju); // http://adresa/istorija -> tačke za grafik
  server.on("/pocni", HTTP_POST, pocniCiklus);  // samo POST: počinje ciklus, nikad ga ne završava
  server.begin();

  pokreniTelegram();
}

void loop() {
  proveriWiFi();                    // poveži se / ponovo se poveži, bez čekanja
  server.handleClient();            // odgovori telefonu ako nešto traži
  treptiLampicom();                 // signalna lampica
  obradiKomande();                  // Počni / Završi / status iz Telegrama

  // Meri na svake 2 sekunde, ali bez delay(): da server za to vreme ne bi "spavao"
  if (millis() - poslednjeMerenje >= 2000) {
    poslednjeMerenje = millis();
    izmeriIIspisi();
    proveriUzbunu(poslednjaTemp);   // Telegram poruka ako treba
    proveriVreme();                 // da li je stiglo tačno vreme
    pozdravi();                     // poruka pri paljenju (jednom)
  }

  // Jednom u minutu upiši prosek u istoriju za grafik
  if (millis() - poslednjaTacka >= KORAK_ISTORIJE) {
    // += a ne = millis(): tačke ostaju na tačno minut razmaka, pa vreme unazad ne "kasni"
    // kad loop() ponekad zakasni (npr. dok se šalje Telegram poruka)
    poslednjaTacka += KORAK_ISTORIJE;
    sacuvajTacku();
  }
}
