#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include "tajne.h"
#include "telegram.h"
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

// Telegram uzbune. Novo stanje mora da potraje POTVRDA ms pre nego što pošaljemo poruku,
// da jedno pogrešno merenje ili kratko otvaranje inkubatora ne bi slali poruke.
enum Stanje { U_REDU, HLADNO, TOPLO, BEZ_SENZORA };
const unsigned long POTVRDA = 30000;                  // ms (30 s)
const unsigned long PONAVLJANJE = 15UL * 60 * 1000;   // ms: podsetnik na 15 min dok uzbuna traje
const float HISTEREZA = 0.2;                          // °C: za povratak u red treba ući malo dublje u opseg
Stanje prijavljeno = U_REDU;        // stanje o kome smo poslednji put poslali poruku
Stanje kandidat = U_REDU;           // stanje koje trenutno merimo, ali još nije potvrđeno
unsigned long kandidatOd = 0;
unsigned long pocetakUzbune = 0;
unsigned long poslednjeUpozorenje = 0;

// Stranica koju telefon dobije. Sama sebi traži temperaturu na svake 2 s, a istoriju na svaki minut.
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

  .kartica { background: #1c1c1e; border-radius: 20px; padding: 16px; margin-top: 28px; }
  .red { display: flex; justify-content: space-between; align-items: center; }
  /* Segmented kontrola: neutralne boje, izabrani segment malo svetliji */
  #periodi { display: flex; background: #2c2c2e; border-radius: 9px; padding: 2px; }
  #periodi button { position: relative; background: none; border: 0; color: #fff; cursor: pointer;
                    font: 600 13px -apple-system, system-ui, sans-serif; height: 30px; min-width: 48px;
                    padding: 0 12px; border-radius: 7px; }
  #periodi button::after { content: ''; position: absolute; inset: -7px 0; }  /* dodir od 44 px */
  #periodi button[aria-pressed="true"] { background: #636366; }

  #grafik { position: relative; height: 230px; margin-top: 16px; touch-action: pan-y;
            user-select: none; -webkit-user-select: none; }
  #grafik svg { position: absolute; inset: 0; overflow: visible; }
  #grafik text { font-size: 11px; fill: #8e8e93; font-variant-numeric: tabular-nums; }
  #grafik text.oznaka { fill: #fff; font-weight: 600; }
  #grafik text.rupa { font-size: 10px; }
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
  </section>

  <section class="kartica">
    <div class="red">
      <h2>Istorija</h2>
      <div id="periodi" role="group" aria-label="Period">
        <button data-sati="1" aria-pressed="false">1 h</button>
        <button data-sati="6" aria-pressed="false">6 h</button>
        <button data-sati="24" aria-pressed="true">24 h</button>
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
const CRTICE_X = { 1: 15, 6: 60, 24: 360 };   // minuta između oznaka vremena

// Granice opsega stižu sa pločice (DONJA_GRANICA / GORNJA_GRANICA u main.cpp),
// pa se menjaju samo na jednom mestu.
let LO = null, HI = null;

const $ = id => document.getElementById(id);
const zarez = v => v.toFixed(1).replace('.', ',');                 // 20.34 -> "20,3"
const kratko = v => Number.isInteger(v) ? String(v) : zarez(v);    // 19 -> "19", 37.5 -> "37,5"
const dvocifreno = n => String(n).padStart(2, '0');
const hhmm = t => { const d = new Date(t); return dvocifreno(d.getHours()) + ':' + dvocifreno(d.getMinutes()); };
const zona = v => v < LO ? 'plava' : v > HI ? 'crvena' : 'zelena';

// 45 s -> "45 s", 300 s -> "5 min", 5520 s -> "1 h 32 min"
function trajanje(ms) {
  const s = Math.floor(ms / 1000);
  if (s < 60) return s + ' s';
  const min = Math.floor(s / 60);
  if (min < 60) return min + ' min';
  return Math.floor(min / 60) + ' h' + (min % 60 ? ' ' + (min % 60) + ' min' : '');
}

// fetch koji odustaje posle 5 s, da stranica ne visi kad pločica ne odgovara
async function uzmi(url) {
  const prekid = new AbortController();
  const tajmer = setTimeout(() => prekid.abort(), 5000);
  try {
    const r = await fetch(url, { signal: prekid.signal, cache: 'no-store' });
    return await r.json();
  } finally { clearTimeout(tajmer); }
}

// ---------- Trenutna temperatura ----------
let temp = null;         // poslednji odgovor sa /temp
let stigao = 0;          // kad je stigao (ms, sat telefona)
let pokusano = false;    // da li je prvi pokušaj završen
let ucitavam = false;
let bioStar = false;

async function osvezi() {
  if (ucitavam) return;                   // prethodni zahtev još traje
  ucitavam = true;
  try {
    temp = await uzmi('/temp');
    stigao = Date.now();
    if (!temp.greska) { LO = temp.donja; HI = temp.gornja; }
  } catch (e) {}
  ucitavam = false;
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
}

// ---------- Istorija ----------
let ist = null;          // poslednji odgovor sa /istorija
let ucitano = 0;         // kad smo ga dobili
let sati = 24;           // izabrani period
let geo = null;          // tačke i razmera poslednjeg crteža, za crosshair
let kurzorX = null;      // gde je prst/miš na grafiku (px), ili null

async function ucitajIstoriju() {
  try {
    ist = await uzmi('/istorija');
    ucitano = Date.now();
    LO = ist.donja; HI = ist.gornja;
    crtaj();
  } catch (e) {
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
  $('sMinNaslov').textContent = 'Min · ' + hhmm(mn.t);
  $('sMaxNaslov').textContent = 'Max · ' + hhmm(mx.t);
  $('sMin').textContent = zarez(mn.v) + ' °C';
  $('sMax').textContent = zarez(mx.v) + ' °C';
  return { mn, mx };
}

function crtaj() {
  const okvir = $('grafik'), svg = $('svg');
  const W = okvir.clientWidth, H = okvir.clientHeight;
  if (!ist || !W || LO === null) return;

  // 1) Tačke iz izabranog perioda. Pločica nema sat, pa vreme svake tačke
  //    računamo unazad od trenutka kad je istorija stigla.
  const korak = ist.korak * 1000, sad = Date.now(), od = sad - sati * 3600000, n = ist.t.length;
  const sirove = [];
  for (let i = 0; i < n; i++) {
    const t = ucitano - (ist.starost + (n - 1 - i) * ist.korak) * 1000;
    if (ist.t[i] !== null && t >= od) sirove.push({ t, v: ist.t[i] });
  }
  const { mn, mx } = statistika(sirove, korak);

  $('prazno').textContent = 'Prva tačka stiže za minut 🐣';
  $('prazno').hidden = sirove.length > 0;
  if (!sirove.length) { svg.innerHTML = ''; geo = null; sakrijKurzor(); return; }

  // 2) Za 24 h spajamo po 5 minuta: linija je prosek, a traka iza nje min i max,
  //    da se kratki skokovi ne izgube.
  const blok = sati === 24 ? 5 * 60000 : korak;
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

  // 4) Prekidi: ako između dve tačke prođe više od 2 očekivana razmaka, linija se prekida
  const segmenti = [[]], rupe = [];
  tacke.forEach((p, i) => {
    if (i && p.t - tacke[i - 1].t > 2 * blok) { segmenti.push([]); rupe.push([tacke[i - 1].t, p.t]); }
    segmenti[segmenti.length - 1].push(p);
  });

  // 5) Razmera: Y obuhvata podatke i ceo opseg, X počinje od prvog podatka
  let dMin = Infinity, dMax = -Infinity;
  for (const p of tacke) { dMin = Math.min(dMin, p.min ?? p.v); dMax = Math.max(dMax, p.max ?? p.v); }
  const yLo = Math.floor(Math.min(dMin, LO) - 0.3), yHi = Math.ceil(Math.max(dMax, HI) + 0.3);
  const korakY = yHi - yLo > 6 ? 2 : 1;
  const t1 = sad, t0 = Math.min(tacke[0].t, t1 - 5 * 60000);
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

  // Periodi bez signala
  for (const [a, b] of rupe) {
    const xa = x(a), xb = x(b);
    s += `<rect x="${f(xa)}" y="${T}" width="${f(xb - xa)}" height="${H - T - B}" fill="rgba(255,255,255,0.06)"/>`;
    if (xb - xa > 64) s += `<text class="rupa" x="${f((xa + xb) / 2)}" y="${T + 12}" text-anchor="middle">bez signala</text>`;
  }

  // Vreme dole, poravnato na okrugla vremena po lokalnom satu
  const kx = CRTICE_X[sati] * 60000, pomak = new Date().getTimezoneOffset() * 60000;
  for (let t = Math.ceil((t0 - pomak) / kx) * kx + pomak; t <= t1; t += kx) {
    const xx = x(t);
    const sidro = xx < L + 18 ? 'start' : xx > W - R - 18 ? 'end' : 'middle';
    s += `<text x="${f(xx)}" y="${H - 6}" text-anchor="${sidro}">${hhmm(t)}</text>`;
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
  geo = { tacke, x, y, W };
  if (kurzorX !== null) pokaziKurzor();
}

// ---------- Crosshair ----------
function pokaziKurzor() {
  if (!geo) return;
  const { tacke, x, y, W } = geo;
  let p = tacke[0];
  for (const q of tacke) if (Math.abs(x(q.t) - kurzorX) < Math.abs(x(p.t) - kurzorX)) p = q;
  const cx = x(p.t), cy = y(p.v);
  $('kLinija').setAttribute('x1', cx); $('kLinija').setAttribute('x2', cx);
  $('kTacka').setAttribute('cx', cx); $('kTacka').setAttribute('cy', cy);
  $('kTacka').setAttribute('fill', BOJA[zona(p.v)]);
  $('kurzor').setAttribute('visibility', 'visible');
  const tip = $('tip');
  tip.textContent = hhmm(p.t) + ' · ' + zarez(p.v) + ' °C';
  tip.hidden = false;
  tip.style.left = Math.max(0, Math.min(W - tip.offsetWidth, cx - tip.offsetWidth / 2)) + 'px';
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
  document.querySelectorAll('#periodi button').forEach(d => d.setAttribute('aria-pressed', d === b));
  sati = Number(b.dataset.sati);
  crtaj();
});

new ResizeObserver(() => crtaj()).observe($('grafik'));   // ponovo nacrtaj kad se promeni širina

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

  // 85,0 je početna vrednost u senzoru: pročitamo je kad merenje nije završeno
  // (kratak prekid napajanja, labav spoj). To nije prava temperatura.
  if (t == 85.0) {
    poslednjaTemp = DEVICE_DISCONNECTED_C;  // ostatak programa to vidi kao "nema senzora"
    uzbuna = true;
    Serial.println("Greska: senzor je vratio 85 (nije stigao da izmeri). Proveri spojeve i napajanje senzora.");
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

// 20.34 -> "20,3", a 19.0 -> "19"
String broj(float v) {
  String s = (v == (int)v) ? String((int)v) : String(v, 1);
  s.replace('.', ',');
  return s;
}

String opseg() {
  return "(cilj " + broj(DONJA_GRANICA) + "–" + broj(GORNJA_GRANICA) + " °C)";
}

// 47 min, 2 h 5 min
String trajanjeTekst(unsigned long ms) {
  unsigned long min = ms / 60000;
  if (min < 60) return String(min) + " min";
  return String(min / 60) + " h " + String(min % 60) + " min";
}

String opisUzbune(Stanje s, float t) {
  String temp = (t == DEVICE_DISCONNECTED_C) ? "" : ": " + broj(t) + " °C " + opseg();
  if (s == TOPLO) return "🔥 Prevruće je" + temp + "\nPilići se kuvaju, proveri grejač!";
  if (s == HLADNO) return "🥶 Prehladno je" + temp + "\nPilićima je zima, proveri grejač!";
  return "🙈 Senzor se ne javlja! Proveri žice termometra.";
}

// Odgovor na /temp u Telegramu (poziva ga telegram.cpp)
String odgovorNaTemp() {
  float t = poslednjaTemp;
  if (t == DEVICE_DISCONNECTED_C) return "🙈 Senzor se ne javlja, ne znam temperaturu.";
  String ikonica = t < DONJA_GRANICA ? "🥶" : t > GORNJA_GRANICA ? "🔥" : "🐥";
  String gde = t < DONJA_GRANICA ? "ispod opsega" : t > GORNJA_GRANICA ? "iznad opsega" : "u opsegu";
  return ikonica + " " + broj(t) + " °C, " + gde + " " + opseg() +
         "\nGrafik: http://" + IME_UREDJAJA + ".local";
}

Stanje trenutnoStanje(float t) {
  if (t == DEVICE_DISCONNECTED_C) return BEZ_SENZORA;
  float donja = DONJA_GRANICA, gornja = GORNJA_GRANICA;
  // Histereza: ako je uzbuna već poslata, 20,95 ↔ 21,05 ne sme da šalje poruke naizmenično
  if (prijavljeno == HLADNO) donja += HISTEREZA;
  if (prijavljeno == TOPLO) gornja -= HISTEREZA;
  if (t < donja) return HLADNO;
  if (t > gornja) return TOPLO;
  return U_REDU;
}

// Zove se posle svakog merenja: odlučuje da li i šta šaljemo na Telegram
void proveriUzbunu(float t) {
  unsigned long sad = millis();
  Stanje s = trenutnoStanje(t);
  if (s != kandidat) {
    kandidat = s;
    kandidatOd = sad;
  }

  if (kandidat != prijavljeno && sad - kandidatOd >= POTVRDA) {
    // Stanje se promenilo i potrajalo je dovoljno dugo
    if (kandidat == U_REDU) {
      posaljiTelegram("🐣 Sve je opet u redu: " + broj(t) + " °C " + opseg() +
                      "\nUzbuna je trajala " + trajanjeTekst(sad - pocetakUzbune) + ".");
    } else {
      if (prijavljeno == U_REDU) pocetakUzbune = kandidatOd;  // uzbuna tek počinje
      posaljiTelegram(opisUzbune(kandidat, t));
      poslednjeUpozorenje = sad;
    }
    prijavljeno = kandidat;
  } else if (prijavljeno != U_REDU && sad - poslednjeUpozorenje >= PONAVLJANJE) {
    // Uzbuna i dalje traje: podseti, ali ne češće od PONAVLJANJE
    posaljiTelegram("⏰ Uzbuna traje već " + trajanjeTekst(sad - pocetakUzbune) + "\n" +
                    opisUzbune(prijavljeno, t));
    poslednjeUpozorenje = sad;
  }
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

  pokreniTelegram();
  // Pošalje se čim se pločica poveže na WiFi. Tako saznaš da je nestajalo struje.
  String razlog = (esp_reset_reason() == ESP_RST_POWERON)
                      ? "🔌 Pločica je uključena (ili se vratila struja)."
                      : "🔄 Pločica se restartovala.";
  posaljiTelegram(razlog + "\nPratim temperaturu " + opseg() + ". Pošalji /temp za trenutnu.");
}

void loop() {
  proveriWiFi();                    // poveži se / ponovo se poveži, bez čekanja
  server.handleClient();            // odgovori telefonu ako nešto traži
  treptiLampicom();                 // signalna lampica

  // Meri na svake 2 sekunde, ali bez delay(): da server za to vreme ne bi "spavao"
  if (millis() - poslednjeMerenje >= 2000) {
    poslednjeMerenje = millis();
    izmeriIIspisi();
    proveriUzbunu(poslednjaTemp);   // Telegram poruka ako treba
  }

  // Jednom u minutu upiši prosek u istoriju za grafik
  if (millis() - poslednjaTacka >= KORAK_ISTORIJE) {
    poslednjaTacka = millis();
    sacuvajTacku();
  }
}
