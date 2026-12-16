/*
  Assistant d'aération – OC01 UTT
  Version connectée à l'application (Firebase Realtime Database, via son API REST)

  Câblage :
    SHT31 intérieur    : SDA 21, SCL 22 (adresse 0x44)
    SHT31 extérieur    : SDA 18, SCL 19 (adresse 0x44, second bus I2C)
    PIR                : 23
    Servo verrou       : 14
    Servo fenêtre      : 15
    Bouton             : 4  (entre la broche et GND)
    LED                : 32
    Buzzer             : 33
    Contact magnétique : 27

  Bibliothèques à installer : Adafruit SHT31, ESP32Servo, ArduinoJson (Benoit Blanchon).
  WiFi, WiFiClientSecure, HTTPClient et time.h sont fournies avec la carte ESP32.
*/

#include <Wire.h>
#include "Adafruit_SHT31.h"
#include <ESP32Servo.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>

// =========================== À REMPLIR ===========================
const char* WIFI_SSID = "Livebox-5AF0";
const char* WIFI_MDP  = "uWUTh9UDZnafd7zWmz";
const char* ESP_EMAIL = "esp32@oc01.fr";              // compte créé dans Firebase Authentication
const char* ESP_MDP   = "irvin_pierre";
// =================================================================

const char* API_KEY = "AIzaSyD-jQGAkA1btbMoIj99phFlAzkvHozT0KI";
const String DB_URL = "https://projet-oc01-aeration-default-rtdb.europe-west1.firebasedatabase.app";

// ---------- Broches ----------
const int I2C_SDA_INT = 21;
const int I2C_SCL_INT = 22;
const int I2C_SDA_EXT = 18;
const int I2C_SCL_EXT = 19;
const int PIN_PIR     = 23;
const int servPinLock = 14;  // Verrou sur GPIO 14
const int servPinFen  = 15;  // Fenêtre sur GPIO 15
const int buttonPin   = 4;
const int ledPin      = 32;
const int buzzPin     = 33;
const int contactPin  = 27;

// ---------- Positions calibrées des servos ----------
const int FEN_FERMEE    = 87;
const int FEN_OUVERTE   = 65;
const int VERROU_BLOQUE = 90;
const int VERROU_LIBRE  = 160;

// ---------- Mesures ----------
float tempInt = 20.0;
float humInt  = 50.0;
float tempExt = 20.0;
float humExt  = 50.0;
bool initInt = false;
bool initExt = false;
int erreursInt = 0;
int erreursExt = 0;

// ---------- Réglages (modifiables depuis l'application) ----------
float tempVisee = 22.0;   // température intérieure visée
float humMax    = 70.0;   // humidité intérieure maximale
float ecartMin  = 1.0;    // écart minimal intérieur - extérieur pour ouvrir
bool alarmeManuelle = false;
bool plageActive    = false;
String plageDebut   = "23:00";
String plageFin     = "07:00";
bool vacancesActive = false;
String vacancesDu   = "";
String vacancesAu   = "";

// ---------- État du système ----------
String mode = "auto";          // "auto" ou "manuel", choisi dans l'application
bool fenetreOuverte = false;   // position demandée au servo
bool verrouille     = true;
bool contactFerme   = true;    // position réelle, lue par le contact magnétique
bool pirActif       = false;
bool alarmeActivee  = false;
bool intrusionEnCours = false;
bool intrusionMemorisee = false;
bool pluieProbable  = false;
String conseil      = "";
bool etatModifie    = true;    // vrai quand l'application doit être mise à jour tout de suite

// ---------- Temporisations & Anti-rebond ----------
unsigned long dernierMouvement = 0;
unsigned long derniereActionManuelle = 0;
bool actionManuelleFaite = false;

int etatAimantStable = -1;
int derniereLectureAimant = -1;
unsigned long dernierChangementAimant = 0;
const unsigned long DELAI_ANTI_REBOND_AIMANT = 150;

const unsigned long DELAI_MIN = 5000;               // anti-à-coups entre deux mouvements automatiques
const unsigned long SUSPENSION_MANUELLE   = 10000; // 30 minutes : pas d'action auto après une action manuelle
const unsigned long INTERVALLE_CAPTEURS   = 2000;
const unsigned long INTERVALLE_COMMANDES  = 2000;
const unsigned long INTERVALLE_ENVOI      = 10000;
const unsigned long INTERVALLE_REGLAGES   = 15000;
const unsigned long INTERVALLE_HISTORIQUE = 60000;

unsigned long tCapteurs = 0, tCommandes = 0, tEnvoi = 0, tReglages = 0, tHistorique = 0, tWifi = 0;

// ---------- Objets ----------
TwoWire I2C_Int = TwoWire(0);
TwoWire I2C_Ext = TwoWire(1);
Adafruit_SHT31 sht31Int = Adafruit_SHT31(&I2C_Int);
Adafruit_SHT31 sht31Ext = Adafruit_SHT31(&I2C_Ext);
Servo servoFenetre;
Servo servoLock;

// ---------- Firebase ----------
WiFiClientSecure clientDb;
String idToken = "";
String reponseFirebase = "";
unsigned long jetonObtenu = 0;
unsigned long dureeJeton = 0;

// ---------- Prototypes ----------
void lireSHT31();
void lirePIR();
void lireContact();
void gererBouton();
void gererFenetre();
void calculerAlarme();
void declencherIntrusion();
void ouvrirFenetre();
void fermerFenetre();
void verrouiller();
void deverrouiller();
void marquerActionManuelle();
void afficherInfos();
void connecterWifi();
void verifierWifi();
bool firebaseConnexion();
int fbRequete(String methode, String chemin, String corps);
void lireCommandes();
void executerCommande(String action);
void lireReglages();
void envoyerMesures();
void envoyerEtat();
void enregistrerHistorique();
void ajouterEvenement(String type, String message);
int enMinutes(String hhmm);
float arrondi(float v);

volatile bool appuiBoutonDetecte = false;
void IRAM_ATTR isrBouton() {
  static unsigned long dernierIsr = 0;
  if (millis() - dernierIsr > 350) {
    appuiBoutonDetecte = true;
    dernierIsr = millis();
  }
}

// =================================================================
void setup() {
  Serial.begin(115200);
  pinMode(buttonPin, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(buttonPin), isrBouton, FALLING);

  pinMode(contactPin, INPUT_PULLUP);
  pinMode(PIN_PIR, INPUT_PULLDOWN);
  pinMode(ledPin, OUTPUT);
  pinMode(buzzPin, OUTPUT);
  digitalWrite(ledPin, LOW);
  digitalWrite(buzzPin, LOW);

  I2C_Int.begin(I2C_SDA_INT, I2C_SCL_INT);
  I2C_Ext.begin(I2C_SDA_EXT, I2C_SCL_EXT);
  if (!sht31Int.begin(0x44)) Serial.println("[ERREUR] SHT31 intérieur introuvable !");
  if (!sht31Ext.begin(0x44)) Serial.println("[ERREUR] SHT31 extérieur introuvable !");

  servoFenetre.attach(servPinFen);
  servoLock.attach(servPinLock);
  servoFenetre.write(FEN_FERMEE);
  delay(400);
  servoLock.write(VERROU_BLOQUE);

  connecterWifi();
  // Heure de Paris par Internet (NTP), pour l'horodatage et la programmation de l'alarme
  configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com");
  clientDb.setInsecure();   // pas de vérification du certificat : acceptable pour un prototype

  Serial.println("Système prêt");
}


// =================================================================
void loop() {
  // Tâches permanentes (locales, fonctionnent même sans Internet)
  lirePIR();
  lireContact();
  gererBouton();

  // Tâches périodiques locales
  if (millis() - tCapteurs >= INTERVALLE_CAPTEURS) {
    tCapteurs = millis();
    lireSHT31();
    calculerAlarme();
    gererFenetre();
    afficherInfos();
  }

  // Échanges avec l'application
  verifierWifi();
  if (WiFi.status() != WL_CONNECTED) return;

  if (millis() - tCommandes >= INTERVALLE_COMMANDES) {
    tCommandes = millis();
    lireCommandes();
  }
  if (millis() - tReglages >= INTERVALLE_REGLAGES || tReglages == 0) {
    tReglages = millis();
    lireReglages();
  }
  if ((etatModifie && millis() - tEnvoi > 1000) || millis() - tEnvoi >= INTERVALLE_ENVOI) {
    tEnvoi = millis();
    envoyerMesures();
    envoyerEtat();
  }
  if (millis() - tHistorique >= INTERVALLE_HISTORIQUE) {
    tHistorique = millis();
    enregistrerHistorique();
  }
}


// ======================= CAPTEURS =======================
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

void lirePIR() {
  bool etat = (digitalRead(PIN_PIR) == HIGH);
  if (etat && !pirActif) {
    Serial.println("Mouvement détecté par le PIR !");
    if (alarmeActivee && !intrusionEnCours) declencherIntrusion();
  } else if (!etat && pirActif) {
    Serial.println("Fin de détection PIR.");
  }
  pirActif = etat;
}

void lireContact() {
  int lectureAimant = digitalRead(contactPin);

  if (lectureAimant != derniereLectureAimant) {
    derniereLectureAimant = lectureAimant;
    dernierChangementAimant = millis();
  }

  if ((millis() - dernierChangementAimant) >= DELAI_ANTI_REBOND_AIMANT) {
    if (lectureAimant != etatAimantStable) {
      etatAimantStable = lectureAimant;
      // Logique inversée : HIGH = aimant présent (fenêtre plaquée)
      contactFerme = (etatAimantStable == HIGH);
      etatModifie = true;

      if (contactFerme) {
        Serial.println("[CAPTEUR AIMANT] DÉTECTÉ (Fenêtre plaquée)");
      } else {
        Serial.println("[CAPTEUR AIMANT] NON DÉTECTÉ (Fenêtre écartée)");
      }
    }
  }
}


// ======================= DÉCISION =======================
void gererBouton() {
  if (!appuiBoutonDetecte) {
    return;
  }
  appuiBoutonDetecte = false;

  if (intrusionEnCours) {
    Serial.println("Bouton ignoré : intrusion en cours");
  } else {
    if (fenetreOuverte) {
      fermerFenetre();
      marquerActionManuelle();
      ajouterEvenement("bouton", "Fenêtre fermée avec le bouton");
    } else {
      ouvrirFenetre();
      marquerActionManuelle();
      ajouterEvenement("bouton", "Fenêtre ouverte avec le bouton");
    }
  }
}

void gererFenetre() {
  // Conditions d'ouverture
  bool tropChaud  = (tempInt > tempVisee + 0.5) && (tempExt < tempInt - ecartMin);
  bool tropHumide = (humInt > humMax) && (tempInt > 17.0);
  bool meteoOk    = (humExt < 85.0);

  // Conditions de fermeture
  bool tempOk = (tempInt < tempVisee - 0.5) || (tempExt > tempInt + 0.5);
  bool humOk  = (humInt < humMax - 10.0);

  pluieProbable = !meteoOk;
  bool fautOuvrir = (tropChaud || tropHumide) && meteoOk;
  bool fautFermer = (tempOk && humOk) || !meteoOk;

  // Conseil affiché dans l'application (calculé dans les deux modes)
  String nouveauConseil;
  if (intrusionEnCours || intrusionMemorisee) {
    nouveauConseil = "Intrusion détectée : fenêtre fermée et verrouillée";
  } else if (!meteoOk) {
    nouveauConseil = "Gardez la fenêtre fermée : humidité extérieure élevée, pluie probable";
  } else if (tropChaud) {
    nouveauConseil = "Ouvrez la fenêtre : il fait " + String(tempInt - tempExt, 1) + " °C de moins dehors";
  } else if (tropHumide) {
    nouveauConseil = "Ouvrez la fenêtre : l'air intérieur est trop humide";
  } else if (tempExt > tempInt + 0.5) {
    nouveauConseil = "Gardez la fenêtre fermée : il fait plus chaud dehors";
  } else {
    nouveauConseil = "Rien à faire pour le moment";
  }

  if (nouveauConseil != conseil) {
    conseil = nouveauConseil;
    etatModifie = true;
  }

  // Actions automatiques : seulement en mode auto, hors intrusion, et pas juste après une action manuelle
  if (mode != "auto" || intrusionEnCours || intrusionMemorisee) {
    return;
  }
  if (actionManuelleFaite && (millis() - derniereActionManuelle < SUSPENSION_MANUELLE)) {
    return;
  }
  if (millis() - dernierMouvement < DELAI_MIN) {
    return;
  }

  if (!fenetreOuverte && fautOuvrir) {
    ouvrirFenetre();
    ajouterEvenement("auto", "Ouverture automatique");
  } else if (fenetreOuverte && fautFermer) {
    fermerFenetre();
    ajouterEvenement("auto", "Fermeture automatique");
  }
}


void marquerActionManuelle() {
  derniereActionManuelle = millis();
  actionManuelleFaite = true;
}


// ======================= ALARME =======================
void calculerAlarme() {
  bool active = alarmeManuelle;
  struct tm t;
  if (getLocalTime(&t, 10)) {
    int maintenant = t.tm_hour * 60 + t.tm_min;
    if (plageActive) {
      int debut = enMinutes(plageDebut);
      int fin = enMinutes(plageFin);
      bool dedans;
      if (debut <= fin) dedans = (maintenant >= debut && maintenant < fin);
      else dedans = (maintenant >= debut || maintenant < fin);   // plage qui passe minuit
      if (dedans) active = true;
    }
    if (vacancesActive && vacancesDu.length() == 10 && vacancesAu.length() == 10) {
      char jour[11];
      strftime(jour, sizeof(jour), "%Y-%m-%d", &t);
      String aujourdhui = jour;
      if (aujourdhui >= vacancesDu && aujourdhui <= vacancesAu) active = true;
    }
  }
  if (active != alarmeActivee) {
    alarmeActivee = active;
    etatModifie = true;
    if (active) {
      Serial.println("Alarme activée");
    } else {
      intrusionMemorisee = false;
      Serial.println("Alarme désactivée");
    }
  }
}

void declencherIntrusion() {
  intrusionEnCours = true;
  intrusionMemorisee = true;
  Serial.println("[ALARME] Intrusion : fermeture et verrouillage");
  fermerFenetre();
  etatModifie = true;
  ajouterEvenement("intrusion", "Intrusion détectée : fenêtre fermée et verrouillée");

  // 15 bips simples (environ 6 secondes)
  for (int i = 0; i < 15; i++) {
    digitalWrite(ledPin, HIGH);
    digitalWrite(buzzPin, HIGH);
    delay(200);
    digitalWrite(ledPin, LOW);
    digitalWrite(buzzPin, LOW);
    delay(200);
  }

  intrusionEnCours = false;
}


// ======================= FENÊTRE =======================
void ouvrirFenetre() {
  intrusionMemorisee = false;
  Serial.println("Déverrouillage puis ouverture...");
  servoLock.write(VERROU_LIBRE);
  verrouille = false;
  delay(600);
  servoFenetre.write(FEN_OUVERTE);
  fenetreOuverte = true;
  dernierMouvement = millis();
  etatModifie = true;
}

void fermerFenetre() {
  Serial.println("Fermeture puis verrouillage...");
  servoFenetre.write(FEN_FERMEE);
  fenetreOuverte = false;
  dernierMouvement = millis();
  etatModifie = true;
  delay(1000);
  verrouiller();
}

void verrouiller() {
  // Verrouillage systématique (le capteur magnétique sert uniquement d'indicateur)
  servoLock.write(VERROU_BLOQUE);
  verrouille = true;
  etatModifie = true;
}

void deverrouiller() {
  servoLock.write(VERROU_LIBRE);
  verrouille = false;
  etatModifie = true;
}


// ======================= WIFI =======================
void connecterWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_MDP);
  Serial.print("Connexion WiFi");
  unsigned long debut = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - debut < 15000) {
    delay(500);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(" connecté, IP : ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println(" échec : le système fonctionne hors ligne");
  }
}

void verifierWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (millis() - tWifi > 30000) {
    tWifi = millis();
    Serial.println("WiFi perdu, nouvelle tentative...");
    WiFi.reconnect();
  }
}


// ======================= FIREBASE =======================
// Connexion avec le compte ESP32 : renvoie un jeton valable environ une heure
bool firebaseConnexion() {
  // Anti-blocage Firebase (attend 30s entre deux tentatives)
  static unsigned long dernierEssai = 0;
  if (dernierEssai != 0 && millis() - dernierEssai < 30000) return false;
  dernierEssai = millis();

  WiFiClientSecure clientAuth;
  clientAuth.setInsecure();
  HTTPClient http;
  http.setTimeout(8000);
  http.begin(clientAuth, String("https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword?key=") + API_KEY);
  http.addHeader("Content-Type", "application/json");

  JsonDocument demande;
  demande["email"] = ESP_EMAIL;
  demande["password"] = ESP_MDP;
  demande["returnSecureToken"] = true;
  String corps;
  serializeJson(demande, corps);

  int code = http.POST(corps);
  String reponse = http.getString();
  http.end();

  if (code != 200) {
    Serial.print("[Firebase] Connexion refusée (");
    Serial.print(code);
    Serial.print(") : ");
    Serial.println(reponse);
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, reponse)) return false;
  idToken = doc["idToken"].as<String>();
  long duree = doc["expiresIn"].as<String>().toInt();
  if (duree < 600) duree = 3600;
  dureeJeton = (unsigned long)(duree - 300) * 1000;   // on renouvelle 5 min avant l'expiration
  jetonObtenu = millis();
  Serial.println("[Firebase] Connecté avec le compte ESP32");
  return true;
}

// Requête vers la base : methode = "GET", "PUT", "PATCH" ou "POST"
int fbRequete(String methode, String chemin, String corps) {
  if (WiFi.status() != WL_CONNECTED) return -1;
  if (idToken == "" || millis() - jetonObtenu > dureeJeton) {
    if (!firebaseConnexion()) return -1;
  }

  HTTPClient http;
  http.setTimeout(5000);
  http.begin(clientDb, DB_URL + chemin + ".json?auth=" + idToken);
  http.addHeader("Content-Type", "application/json");

  int code;
  if (methode == "GET")        code = http.GET();
  else if (methode == "PUT")   code = http.PUT(corps);
  else if (methode == "PATCH") code = http.PATCH(corps);
  else                         code = http.POST(corps);

  if (code > 0) {
    reponseFirebase = http.getString();
  }
  http.end();

  if (code == 401) idToken = "";   // jeton refusé : reconnexion à la prochaine requête
  if (code != 200) {
    Serial.print("[Firebase] ");
    Serial.print(methode);
    Serial.print(" ");
    Serial.print(chemin);
    Serial.print(" -> erreur ");
    Serial.println(code);
  }
  return code;
}

// Lit le bouton cliqué dans l'application et le mode choisi
void lireCommandes() {
  if (fbRequete("GET", "/commandes/action", "") == 200) {
    String action = reponseFirebase;
    action.replace("\"", "");
    action.trim();
    if (action != "aucune" && action != "null" && action != "") {
      executerCommande(action);
      // Remise à zéro : permet de recliquer sur le même bouton
      fbRequete("PUT", "/commandes/action", "\"aucune\"");
    }
  }

  if (fbRequete("GET", "/etat/mode", "") == 200) {
    String nouveauMode = reponseFirebase;
    nouveauMode.replace("\"", "");
    nouveauMode.trim();
    if ((nouveauMode == "auto" || nouveauMode == "manuel") && nouveauMode != mode) {
      mode = nouveauMode;
      Serial.println("Mode : " + mode);
      ajouterEvenement("mode", "Passage en mode " + mode);
    }
  }
}

void executerCommande(String action) {
  Serial.println("Commande reçue de l'application : " + action);
  if (intrusionEnCours && (action == "ouvrir" || action == "deverrouiller")) {
    ajouterEvenement("refus", "Commande refusée : intrusion en cours");
    return;
  }

  if (action == "ouvrir") {
    ouvrirFenetre();
  } else if (action == "fermer") {
    fermerFenetre();
  } else if (action == "verrouiller") {
    if (fenetreOuverte || !contactFerme) {
      Serial.println("Verrouillage refusé : la fenêtre est ouverte");
      ajouterEvenement("refus", "Verrouillage refusé : fermez d'abord la fenêtre");
      return;
    }
    verrouiller();
  } else if (action == "deverrouiller") {
    deverrouiller();
  } else {
    return;   // commande inconnue
  }

  marquerActionManuelle();
  ajouterEvenement("commande", "Commande depuis l'application : " + action);
}


// Lit les seuils et la programmation de l'alarme choisis dans l'application
void lireReglages() {
  if (fbRequete("GET", "/reglages", "") != 200) return;
  JsonDocument doc;
  if (deserializeJson(doc, reponseFirebase)) return;

  if (!doc["temp_visee"].isNull())               tempVisee      = doc["temp_visee"];
  if (!doc["hum_max"].isNull())                  humMax         = doc["hum_max"];
  if (!doc["ecart_min"].isNull())                ecartMin       = doc["ecart_min"];
  if (!doc["alarme_manuelle"].isNull())          alarmeManuelle = doc["alarme_manuelle"];
  if (!doc["alarme_plage"]["active"].isNull())   plageActive    = doc["alarme_plage"]["active"];
  if (!doc["vacances"]["active"].isNull())       vacancesActive = doc["vacances"]["active"];
  if (!doc["alarme_plage"]["debut"].isNull())    plageDebut     = doc["alarme_plage"]["debut"].as<String>();
  if (!doc["alarme_plage"]["fin"].isNull())      plageFin       = doc["alarme_plage"]["fin"].as<String>();
  if (!doc["vacances"]["du"].isNull())           vacancesDu     = doc["vacances"]["du"].as<String>();
  if (!doc["vacances"]["au"].isNull())           vacancesAu     = doc["vacances"]["au"].as<String>();
}

void envoyerMesures() {
  JsonDocument doc;
  doc["temp_int"]   = arrondi(tempInt);
  doc["hum_int"]    = arrondi(humInt);
  doc["temp_ext"]   = arrondi(tempExt);
  doc["hum_ext"]    = arrondi(humExt);
  doc["ecart"]      = arrondi(tempInt - tempExt);
  doc["pluie"]      = pluieProbable;
  doc["horodatage"] = (long) time(nullptr);
  String corps;
  serializeJson(doc, corps);
  fbRequete("PATCH", "/mesures", corps);
}

// N'écrit pas "mode" : c'est l'application qui le choisit
void envoyerEtat() {
  JsonDocument doc;
  doc["fenetre_ouverte"] = !contactFerme;
  doc["verrou"]          = verrouille;
  doc["conseil"]         = conseil;
  doc["alarme_active"]   = alarmeActivee;
  doc["intrusion"]       = intrusionEnCours;
  doc["en_ligne"]        = true;
  String corps;
  serializeJson(doc, corps);
  if (fbRequete("PATCH", "/etat", corps) == 200) etatModifie = false;
}

// Une mesure par minute, pour les courbes de l'application
void enregistrerHistorique() {
  long maintenant = (long) time(nullptr);
  if (maintenant < 1700000000) return;   // heure pas encore synchronisée
  JsonDocument doc;
  doc["temp_int"]   = arrondi(tempInt);
  doc["hum_int"]    = arrondi(humInt);
  doc["temp_ext"]   = arrondi(tempExt);
  doc["hum_ext"]    = arrondi(humExt);
  doc["horodatage"] = maintenant;
  String corps;
  serializeJson(doc, corps);
  fbRequete("POST", "/historique", corps);
}

// Journal des événements affiché dans l'application
void ajouterEvenement(String type, String message) {
  Serial.println("[Événement] " + message);
  if (WiFi.status() != WL_CONNECTED) return;
  JsonDocument doc;
  doc["type"]       = type;
  doc["message"]    = message;
  doc["horodatage"] = (long) time(nullptr);
  String corps;
  serializeJson(doc, corps);
  fbRequete("POST", "/evenements", corps);
}


// ======================= OUTILS =======================
int enMinutes(String hhmm) {
  return hhmm.substring(0, 2).toInt() * 60 + hhmm.substring(3, 5).toInt();
}

float arrondi(float v) {
  return round(v * 10) / 10.0;
}

void afficherInfos() {
  Serial.print("Int : ");
  Serial.print(tempInt, 1);
  Serial.print(" °C, ");
  Serial.print(humInt, 0);
  Serial.print(" %  |  Ext : ");
  Serial.print(tempExt, 1);
  Serial.print(" °C, ");
  Serial.print(humExt, 0);
  Serial.println(" %");

  Serial.print("Fenêtre (aimant) : ");
  if (contactFerme) Serial.print("plaquée");
  else Serial.print("écartée");

  Serial.print("  |  Verrou : ");
  if (verrouille) Serial.print("verrouillé");
  else Serial.print("libre");

  Serial.print("  |  Mode : ");
  Serial.print(mode);

  Serial.print("  |  Alarme : ");
  if (alarmeActivee) Serial.print("activée");
  else Serial.print("désactivée");

  Serial.print("  |  PIR : ");
  if (pirActif) Serial.println("OUI");
  else Serial.println("NON");

  Serial.println("Conseil : " + conseil);
}
