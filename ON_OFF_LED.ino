#include <Arduino.h>  // Fournit les fonctions de base Arduino.
#include <SoftwareSerial.h>  // Permet de communiquer avec le SIM900.
#include "Config.h"  // Charge les reglages du projet.
#include "LedController.h"  // Declare la classe de commande de la LED.

#if COMMUNICATION_MODE == MODE_SMS  // Selectionne le controleur SMS.
#include "SmsController.h"
#elif COMMUNICATION_MODE == MODE_MQTT  // Selectionne le controleur MQTT.
#include "MqttController.h"
#endif

SoftwareSerial sim900(SIM900_RX_PIN, SIM900_TX_PIN);  // Cree le port serie du modem.
LedController led(LED_BUILTIN);  // Commande la LED integree de l'Arduino Uno.

#if COMMUNICATION_MODE == MODE_SMS  // Instancie uniquement le controleur choisi.
SmsController controleur(sim900, led);
#elif COMMUNICATION_MODE == MODE_MQTT
MqttController controleur(sim900, led);
#endif

void setup() {
  led.begin();  // Initialise la LED en position eteinte.
  Serial.begin(115200);  // Ouvre le moniteur serie.
  sim900.begin(9600);  // Configure la vitesse de communication du modem.
  sim900.listen();  // Active la reception sur le port du modem.
  controleur.begin();  // Demarre le controleur choisi.
}

void loop() {
  controleur.loop();  // Traite les donnees et la reconnexion du controleur choisi.
}
