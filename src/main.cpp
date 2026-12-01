#include <Arduino.h>
#include <WiFi.h>
#include "tajne.h"
#include <OneWire.h>
#include <DallasTemperature.h>

const int PIN_SENZOR = 4;           // žuta žica, preko reda 14
OneWire linija(PIN_SENZOR);         // 1-Wire linija na pinu 4
DallasTemperature senzori(&linija); // "prevodilac" za DS18B20

void setup() {
  Serial.begin(115200);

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
}

void loop() {
  senzori.requestTemperatures();    // "izmeri sad" (traje do 0,75 s)
  float t = senzori.getTempCByIndex(0);

  if (t == DEVICE_DISCONNECTED_C) { // biblioteka vraća -127 kad ne razume senzor
    Serial.println("Greska: senzor se ne javlja (-127). Proveri zice i otpornik.");
  } else {
    // ANSI kodovi boja: terminal ih ne ispisuje, nego njima menja boju teksta
    if (t < 19) {
      Serial.print("\033[34m");     // plava: hladno
    } else if (t <= 21) {
      Serial.print("\033[32m");     // zelena: u redu
    } else {
      Serial.print("\033[31m");     // crvena: toplo
    }
    Serial.print("Temperatura: ");
    Serial.print(t, 2);             // dve decimale
    Serial.print(" C");
    Serial.println("\033[0m");      // vrati normalnu boju
  }
  delay(2000);                      // meri svake 2 sekunde
}
