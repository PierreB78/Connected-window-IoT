#include <Wire.h>
#include "Adafruit_SHT31.h"
#include <ESP32Servo.h>


const int I2C_SDA_INT = 21;
const int I2C_SCL_INT = 22;
const int I2C_SDA_EXT = 18;
const int I2C_SCL_EXT = 19;    // capteur humidité/température intérieur/ext
const int PIN_PIR = 23;        
const int servPinFen = 2;    
const int servPinLock = 15;
const int buttonPin = 4;
const int ledPin = 32;
const int buzzPin= 33;


float tempInt = 20.0;
float humInt = 50.0;
float tempExt = 20.0;
float humExt = 50.0;

bool initInt = false;
bool initExt = false;
int erreursInt = 0;
int erreursExt = 0;
float tempVisee = 22.0;
float humMax = 70.0;
bool intrusion = false;
bool fenetreOuverte = false;
bool alarmeActivee = false;
int dernierEtatBouton = HIGH;
unsigned long dernierMouvement = 0;
const unsigned long DELAI_MIN = 60000;
unsigned long dernierMouvement = -DELAI_MIN;


TwoWire I2C_Int = TwoWire(0);
TwoWire I2C_Ext = TwoWire(1);


Adafruit_SHT31 sht31Int = Adafruit_SHT31(&I2C_Int);
Adafruit_SHT31 sht31Ext = Adafruit_SHT31(&I2C_Ext);


Servo servoFenetre;
Servo servoLock;




unsigned long dernierReleveEnv = 0;
const unsigned long INTERVALLE_ENV = 2000; // Lecture toutes les 2 secondes


void lireSHT31();
void lirePIR();
void afficherInfos();
void fenetre();




void setup() {
  Serial.begin(115200);
  pinMode(buttonPin, INPUT_PULLUP);
  pinMode(PIN_PIR, INPUT);
  pinMode(ledPin, OUTPUT);
  pinMode(buzzPin, OUTPUT);


  I2C_Int.begin(I2C_SDA_INT, I2C_SCL_INT);
  I2C_Ext.begin(I2C_SDA_EXT, I2C_SCL_EXT);


  if (!sht31Int.begin(0x44)) {
    Serial.println("[ERREUR] SHT31 Intérieur introuvable !");
  }
  if (!sht31Ext.begin(0x44)) {
    Serial.println("[ERREUR] SHT31 Extérieur introuvable !");
  }
 
  servoFenetre.attach(servPinFen);
  servoFenetre.write(0);
  servoLock.attach(servPinLock);
  servoLock.write(0);


  Serial.println("Système prêt");
  activationAlarme();
}




void loop() {
  unsigned long maintenant = millis();
  //Tâches permanentes:
  lirePIR();
  fenetre();
  //Tâches périodiques:
  if (maintenant - dernierReleveEnv >= INTERVALLE_ENV) {
    dernierReleveEnv = maintenant;
   
    lireSHT31();
    afficherInfos();
  }
}




void lirePIR() {
  bool etatActuel = (digitalRead(PIN_PIR) == HIGH);


  if (etatActuel && !intrusion) {
    Serial.println("Mouvement détecté par le PIR !");
  } else if (!etatActuel && intrusion) {
    Serial.println("Fin de détection PIR.");
  }


  intrusion = etatActuel;
}


void lireSHT31() {
  float tInt = sht31Int.readTemperature();
  float hInt = sht31Int.readHumidity();
  float tExt = sht31Ext.readTemperature();
  float hExt = sht31Ext.readHumidity();

  if (!isnan(tInt) && !isnan(hInt) && tInt > -20 && tInt < 60 && hInt > 1 && hInt < 99) {
    if (!initInt || (abs(tInt - tempInt) < 5 && abs(hInt - humInt) < 15)) {
      tempInt = tInt;
      humInt = hInt;
      initInt = true;
      erreursInt = 0;
    }
  } else {
    erreursInt++;
    if (erreursInt >= 5) {
      tempInt = 20.0;
      humInt = 50.0;
      initInt = false;
    }
  }

  if (!isnan(tExt) && !isnan(hExt) && tExt > -20 && tExt < 60 && hExt > 1 && hExt < 99) {
    if (!initExt || (abs(tExt - tempExt) < 5 && abs(hExt - humExt) < 15)) {
      tempExt = tExt;
      humExt = hExt;
      initExt = true;
      erreursExt = 0;
    }
  } else {
    erreursExt++;
    if (erreursExt >= 5) {
      tempExt = 20.0;
      humExt = 50.0;
      initExt = false;
    }
  }
}


void gererFenetre() {
  // 1. Bouton manuel (prioritaire)
  int etatActuel = digitalRead(buttonPin);
  if (dernierEtatBouton == HIGH && etatActuel == LOW) {
    ouvrirFenetre();
    dernierMouvement = millis();
  }
  dernierEtatBouton = etatActuel;

  // 2. Anti-accoups
  if (millis() - dernierMouvement < DELAI_MIN) {
    return;
  }

  // 3. Conditions d'ouverture
  bool tropChaud  = (tempInt > tempVisee + 0.5) && (tempExt < tempInt - 1.0);
  bool tropHumide = (humInt > humMax) && (tempInt > 17.0);
  bool meteoOk    = (humExt < 85.0); 

  // 4. Conditions de fermeture 
  bool tempOk = (tempInt < tempVisee - 0.5) || (tempExt > tempInt + 0.5);
  bool humOk  = (humInt < humMax - 10.0); 

  // OUVERTURE : trop chaud OU trop humide (et pas de pluie)
  if (!fenetreOuverte && (tropChaud || tropHumide) && meteoOk) {
    ouvrirFenetre();
    dernierMouvement = millis();
  } 
  // FERMETURE : température ET humidité bonnes, OU pluie dehors
  else if (fenetreOuverte && ((tempOk && humOk) || !meteoOk)) {
    ouvrirFenetre();
    dernierMouvement = millis();
  }
}

void ouvrirFenetre() {
  fenetreOuverte = !fenetreOuverte;
  if (fenetreOuverte) {
    Serial.println("Déverrouillage puis ouverture fenêtre...");
    servoLock.write(90);
    delay(600);
    servoFenetre.write(90);
  } else {
    Serial.println("Fermeture puis verrouillage fenêtre...");
    servoFenetre.write(0);
    delay(600);
    servoLock.write(0);
  }
  delay(200);
}

void activationAlarme(){
  if(alarmeActivee){
    for(int i =0; i<10; i++){
      delay(200);
      digitalWrite(ledPin, HIGH);
      digitalWrite(buzzPin, HIGH); 
      delay(200);
      digitalWrite(ledPin, LOW);
      digitalWrite(buzzPin, LOW);
    }
  }
}


void afficherInfos() {
  Serial.print("Température intérieure: ");
  Serial.print(tempInt);
  Serial.print(" °C, Hum: ");
  Serial.print(humInt);
  Serial.println(" %");


  Serial.print("Température extérieure: ");
  Serial.print(tempExt);
  Serial.print(" °C, Hum: ");
  Serial.print(humExt);
  Serial.println(" %");


  Serial.print("État PIR : ");
  Serial.println(intrusion ? "OUI" : "NON");
}
