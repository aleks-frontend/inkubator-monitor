// Korak 2: lampica šalje SOS Morzeovom azbukom ( ... --- ... ).
#include <Arduino.h>

const int LAMPICA = 2;  // plava lampica na većini ESP32 DevKit ploča je na pinu 2
const int JEDINICA = 200;  // osnovna dužina u milisekundama; manji broj = brže treptanje
int brojac = 0;

// Kratak blesak: "tačka" u Morzeovoj azbuci
void tacka() {
  digitalWrite(LAMPICA, HIGH);
  delay(JEDINICA);
  digitalWrite(LAMPICA, LOW);
  delay(JEDINICA);              // kratka pauza između blesaka
}

// Dug blesak: "crta" traje kao tri tačke
void crta() {
  digitalWrite(LAMPICA, HIGH);
  delay(JEDINICA * 3);
  digitalWrite(LAMPICA, LOW);
  delay(JEDINICA);
}

// Pauza između slova (ukupno 3 jedinice)
void pauzaSlovo() {
  delay(JEDINICA * 2);          // jedna jedinica je već odčekana posle poslednjeg bleska
}

void setup() {
  Serial.begin(115200);         // otvori "razgovor" sa laptopom preko USB-a
  pinMode(LAMPICA, OUTPUT);     // pin 2 je izlaz: mi njime upravljamo
  Serial.println("Zdravo iz ESP32!");
}

void loop() {
  // S = ...
  tacka(); tacka(); tacka();
  pauzaSlovo();

  // O = ---
  crta(); crta(); crta();
  pauzaSlovo();

  // S = ...
  tacka(); tacka(); tacka();

  brojac++;
  Serial.print("SOS poslat ");
  Serial.print(brojac);
  Serial.println(". put");

  delay(JEDINICA * 7);          // duža pauza pre nego što se poruka ponovi
}
