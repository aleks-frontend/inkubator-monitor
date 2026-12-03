# Inkubator monitor — plan rada

> **Pravilo:** nova ideja ide u [Ideje za kasnije](#ideje-za-kasnije), a ne u posao koji je trenutno u toku.
> Faze radimo redom. Sledeća faza počinje tek kad je prethodna završena i sačuvana u commit.

## ✅ Urađeno

- [x] DS18B20 meri temperaturu, a Serial je u boji (plava, zelena, crvena)
- [x] Povezivanje na WiFi
- [x] Web stranica sa porukama o pilićima, osvežava se na 2 s
- [x] Plava lampica trepće sporo kad je sve u redu, a brzo kad je uzbuna

## 🧪 Automatski testovi

Pravila uzbuna (30 s potvrde, podsetnik na 15 min, histereza 0,2 °C, −127 i 85 kao greška senzora) su u modulu logike nadzora, `lib/nadzor/`. Modul ne zna za hardver, pa se testira na računaru, bez pločice:

```
pio test -e native
```

- Testovi su u `test/test_nadzor/test_nadzor.cpp`: niz merenja sa izmišljenim vremenom ulazi, a proverava se koje poruke izlaze i da li je uzbuna aktivna.
- Istorija na flešu (`lib/istorija/`, testovi u `test/test_istorija/`): paketi od 10 tačaka, nastavak posle restarta, rupa za vreme bez struje, kružni zapis od ~25 dana, čekanje na NTP i neispravni podaci na flešu. Fleš je u testovima lažno skladište u memoriji.
- Tačno vreme (`lib/vreme/`, testovi u `test/test_vreme/`): vreme Beograda sa letnjim i zimskim računanjem i vreme unazad za tačke izmerene pre nego što je NTP stigao. Samo jedan test: `pio test -e native -f test_vreme`.
- `pio run` i dalje gradi samo za pločicu (`default_envs = esp32dev`).
- Pre uploada na pločicu pokrenuti testove. Telegram, WiFi i web se i dalje proveravaju ručno na pločici.

## Faza 1 — Pouzdana veza (osnova za sve ostalo)

Telegram i grafik zavise od toga da pločica bude stalno na mreži, pa ovo radimo prvo.

- [x] **1.1 Više WiFi mreža:** pločica pamti kućnu, kancelarijsku i mrežu na licu mesta, pa se sama poveže na najjaču dostupnu. Spisak je u `src/tajne.h`.
- [x] **1.2 Rad bez WiFi-ja:** merenje i lampica rade i kad mreže nema. Ranije se pločica zaglavljivala u petlji `Povezujem se.....`.
- [x] **1.3 Automatsko ponovno povezivanje:** ako WiFi pukne, pločica sama pokušava ponovo na svakih nekoliko sekundi, bez restarta.
- [x] **1.4 Stalna adresa `http://inkubator.local`** (mDNS).
  - [ ] Proveriti na iPhone-u i na Androidu
  - [ ] Ako Android ne radi: rezervisati IP adresu u ruteru (DHCP rezervacija)
- [x] **1.5 Test prekida veze:** isključiti ruter na ~30 s.
  - [x] Lampica i dalje trepće, a temperatura se i dalje ispisuje
  - [x] U monitoru piše `WiFi: veza izgubljena`
  - [x] Kad se ruter vrati, piše `WiFi: povezan na ...` i stranica opet radi

## Faza 2 — Grafik temperature ⭐ najbitnije

- [x] **2.1** Pločica pamti merenja u memoriji, jedno na svaki minut, za poslednja 24 h (1440 tačaka).
- [x] **2.2** Nova adresa `/istorija` vraća sva sačuvana merenja.
- [x] **2.3** Grafik u panelu koji izlazi odozdo (dugme 📈 Istorija), da glavni ekran ostane veliki brojevi:
  - linija temperature
  - zona dozvoljenog opsega obojena zeleno
  - izbor perioda: 1 h, 6 h ili 24 h
- [x] **2.4** Min/max/prosek za izabrani period
- [x] **2.5 Redizajn (varijanta 1a):** grafik direktno na stranici, bez panela. Na laptopu dve kolone. Linija je obojena po zonama, prekidi su označeni „bez signala“, ima crosshair i statistiku (u opsegu %, van opsega, min i max sa vremenom). Ekran „Nema veze“ se pojavljuje posle 60 s bez odgovora.
- [x] **2.6 Tačno vreme (NTP):** pločica posle povezivanja na WiFi dobija vreme Beograda (letnje i zimsko), a `/istorija` šalje vreme poslednje tačke. Tačke izmerene pre toga dobijaju vreme unazad. Bez interneta grafik radi kao ranije, po satu telefona.
  - [ ] Ručna provera: restart, u monitoru piše `Vreme: ...`, a grafik posle ~10 min pokazuje tačne sate
- [x] **2.7 Istorija preživi restart (LittleFS):** minutni proseci se čuvaju na flešu, u stotinkama °C (2 bajta po tački), kao kružni zapis od ~25 dana. Upis ide u paketima od 10 tačaka, pa se pri nestanku struje gubi najviše ~10 min. Posle paljenja grafik nastavlja gde je stao, a vreme bez struje ostaje prazno. Bez NTP-a tačke čekaju u RAM-u i ne upisuju se sa pogrešnim vremenom. Logika je u `lib/istorija/` (testovi u `test/test_istorija/`), a `src/skladiste.cpp` je tanak adapter za LittleFS (fajl `/i<broj>` po segmentu od 2048 minuta, tj. jedan blok fleša).
  - [ ] Ručna provera: izvući napajanje na nekoliko minuta, vratiti ga. Grafik za 24 h pokazuje i tačke od pre isključenja, a između je prazno.
  - [ ] Ručna provera: više puta zaredom izvući napajanje oko upisa (na ~10 min). Istorija ostaje čitava.
  - [ ] Ručna provera: prvo paljenje posle uploada sa praznim flešom radi bez greške (`Fleš: istorija zauzima ...` u monitoru).
- Odlučeno: istorija se čuva na pločici (fleš), ne na internetu.

## Faza 3 — Telegram obaveštenja ⭐ najbitnije

- [x] **3.1** Napraviti bota preko @BotFather, a token i chat ID upisati u `tajne.h`
- [x] **3.2** Poruka kad temperatura izađe iz opsega 🔥/🥶
- [x] **3.3** Ponavljanje na svakih 15 min dok uzbuna traje (bez spama)
- [x] **3.4** Poruka „sve je opet u redu 🐣“ kad se temperatura vrati u opseg
- [x] **3.5** Uzbuna kad se senzor ne javlja
- [x] **3.6** Komanda `/temp` u Telegramu vraća trenutnu temperaturu
- [x] **3.7** (opciono) Poruka „pločica je ponovo uključena“ posle nestanka struje
- [x] **3.8 Nestanak struje: poruka i siva zona na grafiku** (#6): pločica na svaki minut upiše u NVS „radim“ (tačno vreme). Pri paljenju nadzor (`lib/nadzor`) uporedi taj trenutak sa vremenom paljenja: razmak duži od 2 min je period „nije radila“, „⚡ bez struje“ ako je restart zbog uključenja napajanja (ili pada napona, BROWNOUT), inače „restart“. Poruka „🔌 Struja se vratila, nije je bilo 35 min.“ u aktivnom ciklusu ima dugmad [⏹ Završi ciklus] [▶️ Nastavi]. Bez NTP-a poruka ide bez trajanja (posle 2 min), a period se ne beleži. Poslednjih 16 perioda je u NVS-u, `/istorija` ih šalje kao `prekidi`, a grafik ih crta kao sive zone sa početkom, krajem i trajanjem (i u oblačiću na dodir).
  - [ ] Ručna provera: izvući napajanje na 5 min (poruka sa trajanjem, siva zona), upload (bez „bez struje“), paljenje bez interneta (poruka bez trajanja)
- [x] **3.9 Zagrevanje na početku ciklusa** (#7): „Počni“ vodi u *Zagrevanje*. Dok temperatura prvi put ne uđe u opseg, „🥶 hladno“ se ne javlja, a „🔥 toplo“ i greška senzora rade. Ulazak u opseg, posle potvrde od 30 s, prebacuje u *Ciklus aktivan* („✅ Temperatura je u opsegu, nadzor je aktivan, dan 1 od 21“), a dan 1 počinje tada. Ako za 6 h (tačno vreme od „Počni“, pa ga restart ne vraća na nulu) temperatura ne uđe u opseg, hladno postaje obična uzbuna („⏰ Inkubator se zagreva već 6 h…“, podsetnik na 15 min). Faza ciklusa se čuva u NVS-u (`faza`; stari `aktivan` se pri čitanju prevodi). `/status` i `/temp` pokazuju „Zagrevanje, traje 2 h 5 min“.
  - [ ] Ručna provera: „Počni“ sa hladnim inkubatorom (bez uzbune), restart tokom zagrevanja (`Ciklus: zagrevanje` u monitoru), poruka ✅ kad uđe u opseg
- [x] **3.10 Automatsko prepoznavanje ciklusa i podsetnici** (#8): kad korisnik ne odgovori, sistem bira nadzor uključen. Bez ciklusa, kad temperatura pređe prag naviše (5 °C ispod donje granice, posle potvrde od 30 s), stiže jedan predlog „🌡 Izgleda da si upalio inkubator. Da počnem ciklus?“ [▶️ Počni ciklus]; ako je posle toga ugašen (1 h ispod praga), sledeće paljenje dobija novi predlog. Ako posle predloga temperatura bude 1 h u opsegu bez odgovora, ciklus počinje sam (odmah *Ciklus aktivan*, dan 1 od ulaska u opseg, uz dugme [⏹ Završi ciklus]). U aktivnom ciklusu, posle 3 h hladnoće stiže jedno pitanje „❓ Inkubator je hladan već 3 h. Da li je ciklus završen?“ [⏹ Završi ciklus] [Ne, nastavi]; uzbune se nastavljaju, a ciklus se nikad ne zatvara sam zbog hladnoće ili senzora. Od dana 21 podsetnik jednom dnevno (📅), a dana 25 ciklus se zatvara sam. Posle „Završi“ topao inkubator ne daje predlog (treba videti novo zagrevanje), a hladan ne šalje ništa. Oznake „već poslato“ su u NVS-u (`predlog`, `pitanoHladno`, `podsetnik`), pa se ništa ne ponavlja posle restarta. Pragovi su konstante na vrhu `lib/nadzor/nadzor.cpp`.
  - [ ] Ručna provera: upaliti hladan inkubator bez ciklusa (jedan predlog), restart tokom zagrevanja (bez novog predloga)

## Faza 4 — Sigurnosna mreža (pre lica mesta)

- [x] **4.1 Heartbeat: uzbuna kad pločica ćuti** ⭐ najbitnije
  - Problem: kad nestane struje, ugase se inkubator, pločica i ruter, pa niko ne može da pošalje poruku. Poruka 3.7 stigne tek kad se struja vrati, možda posle 5 sati.
  - Rešenje: pločica na svakih 5 min pinguje spoljni servis (npr. healthchecks.io, besplatan, ima Telegram integraciju). Ako pingovi prestanu, **servis** šalje poruku „inkubator se ne javlja 10 min“.
  - Pokriva nestanak struje, pad WiFi-ja i zamrznutu pločicu.
  - Za nalog treba email (pravim ga sam).
- [x] **4.2 85 °C tretirati kao grešku, isto kao −127**
  - DS18B20 javi 85,0 posle restarta ili slabog kontakta. Sad bi ušlo u minutni prosek i napravilo skok na grafiku (uzbunu ne bi izazvalo, jer se ne zadrži 30 s). U inkubatoru 85 nikad nije stvarna temperatura.
  - Izmena u `izmeriIIspisi()`: `if (t == DEVICE_DISCONNECTED_C || t == 85.0) {`
- [x] **4.3 Veća particija za program**
  - Flash je pun 90,4 %. Još jedna biblioteka (SHT41, HTTPS za heartbeat) i program neće stati.
  - U `platformio.ini`: `board_build.partitions = min_spiffs.csv` → 1,9 MB za program, a ostaje mesta za fajl sistem ako kasnije čuvamo istoriju za svih 21 dan.

## Web — stanje ciklusa

- [x] **Stanje i dugme „Počni ciklus“** (#9): stranica uz temperaturu (na 2 s) pokazuje „Nema aktivnog ciklusa“, „Zagrevanje“ ili „Dan N od 21“. Dugme „▶️ Počni ciklus“ vidi se samo dok ciklus ne traje. POST `/pocni` zove istu akciju kao Telegram dugme, sačuva stanje i pošalje potvrdu. Ponovljen POST dok ciklus traje ništa ne menja. Na webu nema načina da se ciklus završi.
  - [ ] Ručna provera na telefonu i laptopu

## Faza 5 — Na licu mesta

- [ ] Granice na 37–38 °C (ili koliko traži inkubator)
- [ ] Upisati WiFi mrežu sa lica mesta
- [ ] Kućište, napajanje i učvršćivanje senzora
- [ ] Probni rad 24 h pre nego što se stave jaja

## ❓ Otvorena pitanja

- Da li na licu mesta postoji WiFi? Ako ne postoji, treba razmisliti o mobilnom ruteru sa SIM karticom.
- Da li imamo pristup ruteru na licu mesta (za rezervaciju IP adrese)?

## Ideje za kasnije

_Ovde upisujemo nove ideje. Nijedna se ne radi dok se ne premesti u neku fazu._

- Senzor vlažnosti (npr. SHT31 ili DHT22). Vlažnost je važna za leženje.
- Više senzora temperature (npr. vrh i dno inkubatora)
- Brojač dana leženja (npr. „Dan 12 od 21, za 3 dana prestanite sa okretanjem“)
- Zujalica (buzzer) kao zvučni alarm

## ❌ Odbačeno

- **Relej za grejač:** inkubator ima svoj termostat. Naš uređaj ostaje nezavisni posmatrač koji samo meri i javlja, a ne upravlja grejanjem.
