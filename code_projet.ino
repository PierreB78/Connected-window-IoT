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




float tempInt;
float humInt;
float tempExt;
float humExt;
bool intrusion = false;
bool fenetreOuverte = false;
int dernierEtatBouton = HIGH;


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
  intrusionDetectee();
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


  if (!isnan(tInt)) {
    tempInt = tInt;
  } else {
    Serial.println("[ALERTE] Échec lecture temp Int");
  }


  if (!isnan(hInt)) {
    humInt = hInt;
  } else {
    Serial.println("[ALERTE] Échec lecture hum Int");
  }


  if (!isnan(tExt)) {
    tempExt = tExt;
  } else {
    Serial.println("[ALERTE] Échec lecture temp Ext");
  }


  if (!isnan(hExt)) {
    humExt = hExt;
  } else {
    Serial.println("[ALERTE] Échec lecture hum Ext");
  }
}


void fenetre() {
  int etatActuel = digitalRead(buttonPin);
  if (dernierEtatBouton == HIGH && etatActuel == LOW) {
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


  dernierEtatBouton = etatActuel;
}


void intrusionDetectee(){
  for(int i =0; i<10; i++){
    delay(200);
    digitalWrite(ledPin, HIGH);
    digitalWrite(buzzPin, HIGH);
    delay(200);
    digitalWrite(ledPin, LOW);
    digitalWrite(buzzPin, LOW);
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
