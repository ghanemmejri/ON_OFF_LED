// Evite plusieurs inclusions du meme fichier d’en-tete.
#ifndef MQTT_CONTROLLER_H
// Marque cet en-tete comme deja inclus.
#define MQTT_CONTROLLER_H

// Inclut la configuration du projet.
#include "Config.h"

// Compile ce module seulement si le mode MQTT est selectionne.
#if COMMUNICATION_MODE == MODE_MQTT
// Inclut les fonctions et types Arduino.
#include <Arduino.h>
// Inclut le port serie logiciel.
#include <SoftwareSerial.h>
// Inclut le controleur de la LED de l'Arduino.
#include "LedController.h"

// Mode MQTT uniquement. Les reponses et les notifications du SIM900
// sont lues par un parseur unique. Ce code est un prototype de test.
// Declare l’objet qui gere le modem et les echanges MQTT.
class MqttController {
// Expose les fonctions utilisables depuis le programme principal.
public:
  // Construit le controleur avec les objets modem et LED existants.
  MqttController(SoftwareSerial &modem, LedController &ledController);
  // Prepare le modem et lance la premiere tentative de connexion.
  void begin();
  // Fait progresser la machine a etats sans attente active.
  void loop();

// Reserve les etats et outils suivants a l’objet MQTT.
private:
  // Liste les etapes de la machine a etats du modem et de MQTT.
  enum Stage : uint8_t {
    // Declare les etapes supplementaires de la machine a etats.
    BACKOFF, WAIT_COMMAND, AT_SYNC, ECHO_OFF, SIM_READY, GSM_REG, GPRS_REG,
    // Declare les etapes supplementaires de la machine a etats.
    SIGNAL, ATTACHED, SHUT_IP, SINGLE_IP, NORMAL_MODE, SEND_PROMPT_MODE,
    // Declare les etapes supplementaires de la machine a etats.
    QUICK_SEND, AUTO_RX, IP_HEADER, NO_REMOTE_IP, NO_PROTOCOL, SET_APN,
    // Declare les etapes supplementaires de la machine a etats.
    BRING_UP, GET_IP, START_TCP, SEND_CONNECT_PROMPT, SEND_CONNECT_DONE,
    // Declare les etapes supplementaires de la machine a etats.
    WAIT_CONNACK, SEND_SUB_PROMPT, SEND_SUB_DONE, WAIT_SUBACK, ONLINE,
    // Declare les etapes supplementaires de la machine a etats.
    SEND_PING_PROMPT, SEND_PING_DONE, WAIT_PINGRESP, SEND_QUEUE_PROMPT,
    // Poursuit le traitement de l’expression ou du bloc en cours.
    SEND_QUEUE_DONE, WAIT_STATE_ACK
  };
  // Liste les types d’actions presentes dans la file MQTT.
  enum QueueKind : uint8_t { SEND_PUBACK, LED_COMMAND, SEND_RESULT };
  // Associe un type d’action a son identifiant ou a sa valeur.
  struct QueueItem { QueueKind kind; uint16_t packetId; };

  // Delai avant une tentative de reconnexion, en millisecondes.
  static const unsigned long RETRY_MS = 15000UL;
  // Intervalle d’envoi du ping MQTT, en millisecondes.
  static const unsigned long KEEPALIVE_SEND_MS = 30000UL;
  // Delai maximal d’attente d’une confirmation MQTT.
  static const unsigned long MQTT_ACK_MS = 20000UL;
  // En reception, la longueur restante inclut le topic, le Packet ID et le JSON.
  static const uint8_t RX_MAX = 192;
  // En emission, compter le paquet complet, y compris l'en-tete de longueur variable.
  static const uint8_t TX_MAX = 160;
  // Nombre maximal d’actions dans la file.
  static const uint8_t QUEUE_CAPACITY = 6;

  // Reference vers le port serie logiciel du modem.
  SoftwareSerial &sim900;
  // Reference vers le controleur de la LED.
  LedController &led;
  // Etapes courante, suivante en attente et origine de la commande.
  Stage stage = BACKOFF, pendingStage = BACKOFF, pendingOrigin = BACKOFF;
  // Delais de la commande AT planifiee.
  unsigned long pendingTimeout = 0, pendingDelay = 0;
  // Pointeur sur la commande AT stockee en memoire programme.
  const __FlashStringHelper *pendingFlash = NULL;
  // Tampon pour une commande AT construite dynamiquement.
  char pendingText[90] = {};
  // Indique ou se trouve la commande AT en attente.
  bool pendingIsFlash = false;
  // Instants et delai utilises pour surveiller l’etape.
  unsigned long stageSince = 0, timeoutMs = 0, lastByteAt = 0;
  // Instants du dernier envoi MQTT et des derniers octets recus.
  unsigned long lastMqttTx = 0, rawLastByte = 0, mqttLastByte = 0;
  // Indicateurs de disponibilite du modem et du reseau.
  bool ready = false, sawSim = false, sawRegistered = false, sawAttached = false, sawIp = false;
  // Indicateurs de reception des confirmations MQTT.
  bool gotConnack = false, gotSuback = false, gotPingresp = false;
  // Etats de reception binaire et de debordement des lignes.
  bool inRaw = false, lineOverflow = false;
  // Nombre d’octets binaires IPD restant a lire.
  uint16_t rawRemaining = 0;
  // Tampon de lecture des lignes de texte du modem.
  char line[100] = {};
  // Nombre de caracteres actuellement presents dans la ligne.
  uint8_t lineLen = 0;
  // Tampon d'emission distinct du paquet en cours de reception.
  uint8_t packet[TX_MAX] = {};
  // Taille attendue et etat du decodeur MQTT entrant.
  uint8_t expectedSend = 0, mqttPhase = 0, mqttHeader = 0;
  // MQTT encode la longueur restante sur un a quatre groupes de sept bits.
  uint8_t lengthShift = 0;
  uint32_t mqttLength = 0, mqttPosition = 0;
  // Le Packet ID reste accessible meme si le topic depasse le tampon.
  uint16_t skippedPacketId = 0;
  uint8_t payload[RX_MAX] = {};
  // Nombre maximal d’actions dans la file.
  QueueItem outgoing[QUEUE_CAPACITY] = {};
  // Nombre d’elements actuellement presents dans la file.
  uint8_t queueCount = 0;
  // Identifiants MQTT du prochain statut et du statut en attente.
  uint16_t nextStatusId = 2, inFlightStatusId = 0;
  // Indique si le broker a confirme la reception du statut.
  bool gotStatusPuback = false;

  // Ajoute une action MQTT a la file si une place reste disponible.
  bool queueItem(QueueKind kind, uint16_t packetId);
  // Change l’etape de connexion et initialise son delai maximal.
  void setStage(Stage next, unsigned long timeout);
  // Reinitialise les etats du decodeur et de la file MQTT.
  void resetParser();
  // Signale une erreur et programme une nouvelle tentative.
  void fail(const __FlashStringHelper *reason);
  // Planifie une commande AT stockee en memoire programme.
  void sendAT(const __FlashStringHelper *command, Stage next, unsigned long timeout);
  // Planifie une commande AT construite dans un tampon RAM.
  void sendDynamic(const char *command, Stage next, unsigned long timeout);
  // Envoie au modem la commande AT en attente.
  void executePendingCommand();
  // Prepare CIPSEND pour transmettre la longueur indiquee.
  void requestSend(uint8_t length, Stage next);
  // Prepare la connexion MQTT au broker.
  void beginConnect();
  // Prepare l’abonnement MQTT au topic de commande.
  void beginSubscribe();
  // Prepare le ping MQTT pour maintenir la session.
  void beginPing();
  // Prepare le premier element de la file MQTT pour transmission.
  void beginQueuedSend();
  // Construit le paquet de resultat avant d'annoncer sa taille au SIM900.
  uint8_t buildStatusPacket(bool on);
  // Ecrit l'en-tete MQTT et renvoie l'index du premier octet du corps.
  uint8_t startPacket(uint8_t header, uint8_t remaining);
  // Construit puis transmet le paquet adapte a l’etape courante.
  void sendMqttPacket(Stage prompt);
  // Traite un paquet MQTT complet suivant son type.
  void handleMqtt();
  // Applique a la LED l'ordre en tete de file.
  void processLedCommand();
  // Reconstitue les paquets MQTT octet par octet.
  void feedMqtt(uint8_t byteValue);
  // Verifie qu’une chaine est une adresse IPv4 non nulle.
  bool validIp(const char *text);
  // Analyse une ligne de reponse ou notification du modem.
  void handleLine(char *text);
  // Lit le port modem et distribue les donnees AT et MQTT.
  void pump();
};
// Termine le bloc de compilation conditionnelle.
#endif
// Termine le bloc de compilation conditionnelle.
#endif
