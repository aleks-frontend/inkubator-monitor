# Inkubator monitor — plan rada

> **Pravilo:** nova ideja ide u [Ideje za kasnije](#ideje-za-kasnije), a ne u posao koji je trenutno u toku.
> Faze radimo redom. Sledeća faza počinje tek kad je prethodna završena i sačuvana u commit.

## ✅ Urađeno

- [x] DS18B20 meri temperaturu, a Serial je u boji (plava, zelena, crvena)
- [x] Povezivanje na WiFi
- [x] Web stranica sa porukama o pilićima, osvežava se na 2 s
- [x] Plava lampica trepće sporo kad je sve u redu, a brzo kad je uzbuna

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
- [ ] **Odluka kasnije:** da li je potrebna istorija koja preživi restart i duža od 24 h. Ako jeste, čuvamo je na internetu (cloud), a to omogućava i gledanje grafika van kuće.

## Faza 3 — Telegram obaveštenja ⭐ najbitnije

- [x] **3.1** Napraviti bota preko @BotFather, a token i chat ID upisati u `tajne.h`
- [x] **3.2** Poruka kad temperatura izađe iz opsega 🔥/🥶
- [x] **3.3** Ponavljanje na svakih 15 min dok uzbuna traje (bez spama)
- [x] **3.4** Poruka „sve je opet u redu 🐣“ kad se temperatura vrati u opseg
- [x] **3.5** Uzbuna kad se senzor ne javlja
- [x] **3.6** Komanda `/temp` u Telegramu vraća trenutnu temperaturu
- [x] **3.7** (opciono) Poruka „pločica je ponovo uključena“ posle nestanka struje

## Faza 4 — Na licu mesta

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
