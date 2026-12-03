// Telegram bot: šalje uzbune i odgovara na komande. Takođe šalje heartbeat ping (4.1).
// Sve radi u posebnom zadatku u pozadini (na drugom jezgru procesora),
// pa spora internet veza ne usporava merenje, lampicu ni web stranicu.
#pragma once
#include <Arduino.h>

// Pokreće pozadinski zadatak. Zove se jednom, iz setup().
void pokreniTelegram();

// Stavlja poruku u red i odmah se vraća. Poruka se šalje čim ima WiFi-ja.
void posaljiTelegram(const String& tekst);

// Tekst odgovora na komandu /temp. Napisan je u main.cpp, jer tamo je temperatura.
String odgovorNaTemp();
