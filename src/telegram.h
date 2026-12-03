// Telegram bot: šalje uzbune i poruke sa dugmadima i prima komande i pritiske na dugmad.
// Takođe šalje heartbeat ping (4.1).
// Sve radi u posebnom zadatku u pozadini (na drugom jezgru procesora),
// pa spora internet veza ne usporava merenje, lampicu ni web stranicu.
#pragma once
#include <Arduino.h>
#include <vector>
#include "nadzor.h"

// Šta je korisnik tražio (kucana komanda ili dugme). Odgovor sastavlja loop(),
// jer su tamo nadzor i temperatura; zadatak Telegrama ih ne dira.
enum class Komanda : uint8_t { TEMP, STATUS, POCNI, ZAVRSI, NASTAVI };

// Pokreće pozadinski zadatak. Zove se jednom, iz setup().
void pokreniTelegram();

// Stavlja poruku (sa dugmadima ispod, ako ih ima) u red i odmah se vraća.
// Poruka se šalje čim ima WiFi-ja.
void posaljiTelegram(const String& tekst, const std::vector<Dugme>& dugmad = {});

// Sledeća komanda iz vlasnikovog chata, ako je stigla. Ne čeka.
bool uzmiKomandu(Komanda& k);
