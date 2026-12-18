// Inclut la configuration du projet.
#include "Config.h"
// Compile ce module seulement si le mode MQTT est selectionne.
#if COMMUNICATION_MODE == MODE_MQTT
// Inclut la declaration du controleur MQTT.
#include "MqttController.h"
// Inclut les fonctions de manipulation des chaines.
#include <string.h>
// Inclut les conversions numeriques de la bibliotheque C.
#include <stdlib.h>
// Inclut les fonctions de formatage des chaines.
#include <stdio.h>

#include "EquipmentCommand.h"  // Validation du JSON recu par MQTT.

namespace {
// Les paquets emis par l'Uno tiennent dans 160 octets, donc deux chiffres suffisent.
constexpr size_t packetSize(size_t remaining) {
  return remaining + (remaining < 128 ? 2 : 3);
}

// Accepte un topic fixe ou un filtre contenant un seul niveau + reserve a la carte.
// Le broker transmet le nom concret du topic, sans le joker de l'abonnement.
bool matchesCommandTopic(const uint8_t *topic, uint16_t length) {
  const char *filter = MQTT_TOPIC;
  const char *plus = strchr(filter, '+');
  if (!plus) return length == strlen(filter) && !memcmp(topic, filter, length);
  const size_t prefix = plus - filter;
  const size_t suffix = strlen(plus + 1);
  const size_t idSize = sizeof(EQUIPMENT_ID) - 1;
  if ((prefix && plus[-1] != '/') || (suffix && plus[1] != '/') ||
      strchr(plus + 1, '+') || strpbrk(EQUIPMENT_ID, "/+#")) return false;
  return length == prefix + idSize + suffix &&
         !memcmp(topic, filter, prefix) &&
         !memcmp(topic + prefix, EQUIPMENT_ID, idSize) &&
         !memcmp(topic + prefix + idSize, plus + 1, suffix);
}
}  // namespace

// Construit le controleur avec les objets modem et LED existants.
MqttController::MqttController(SoftwareSerial &modem, LedController &ledController)
  : sim900(modem), led(ledController) {
  static_assert(packetSize(12 + sizeof(MQTT_CLIENT_ID) - 1) <= TX_MAX, "MQTT_CLIENT_ID trop long");
  static_assert(packetSize(5 + sizeof(MQTT_TOPIC) - 1) <= TX_MAX, "MQTT_TOPIC trop long");
}

// Prepare le modem et lance la premiere tentative de connexion.
void MqttController::begin() {
  // Active l’ecoute du port serie logiciel du SIM900.
  sim900.listen();
  // Affiche les informations ou le diagnostic sur le moniteur serie.
  Serial.println(F("SIM900 MQTT + LED Arduino - MQTT UUID v2"));
  Serial.println(F("Equipment ID : " EQUIPMENT_ID));  // Affiche l'adresse de cette carte.
  Serial.println(F("Exemple : {\"equipmentId\":\"" EQUIPMENT_ID "\",\"command\":\"ON\"}"));
  // Memorise l’instant courant pour le suivi des delais.
  lastByteAt = millis();
  // Passe a l’etape indiquee avec son delai maximal.
  setStage(BACKOFF, 4000UL);
}

// Ajoute une action MQTT a la file si une place reste disponible.
bool MqttController::queueItem(QueueKind kind, uint16_t packetId) {
  // Refuse l’ajout lorsque la file a atteint sa capacite.
  if (queueCount >= QUEUE_CAPACITY) return false;
  // Stocke le type de la nouvelle action dans la file.
  outgoing[queueCount].kind = kind;
  // Stocke son identifiant MQTT ou sa valeur associee.
  outgoing[queueCount].packetId = packetId;
  // Incremente le nombre d’elements de la file.
  queueCount++;
  // Renvoie le resultat de cette fonction a son appelant.
  return true;
}

// Change l’etape de connexion et initialise son delai maximal.
void MqttController::setStage(Stage next, unsigned long timeout) {
  // Enregistre la prochaine etape comme etape courante.
  stage = next;
  // Memorise l’instant courant pour le suivi des delais.
  stageSince = millis();
  // Memorise le delai maximal autorise pour cette etape.
  timeoutMs = timeout;
}

// Reinitialise les etats du decodeur et de la file MQTT.
void MqttController::resetParser() {
  // Efface la ligne AT et reinitialise la reception binaire IPD.
  lineLen = 0; lineOverflow = false; inRaw = false; rawRemaining = 0;
  // Ramene le decodeur MQTT a son etat initial.
  mqttPhase = 0; mqttPosition = 0; mqttLength = 0;
  lengthShift = 0; skippedPacketId = 0;
  // Efface les indicateurs des confirmations MQTT.
  gotConnack = gotSuback = gotPingresp = false;
  // Efface la confirmation et l’identifiant du statut en cours.
  gotStatusPuback = false; inFlightStatusId = 0;
  // Vide logiquement la file des actions MQTT.
  queueCount = 0;
}

// Signale une erreur et programme une nouvelle tentative.
void MqttController::fail(const __FlashStringHelper *reason) {
  // Affiche les informations ou le diagnostic sur le moniteur serie.
  Serial.print(F("ERREUR : ")); Serial.println(reason);
  // Teste les etapes en attente du prompt d’envoi du modem.
  if (stage == SEND_CONNECT_PROMPT || stage == SEND_SUB_PROMPT ||
      // Complete la condition commencee sur la ligne precedente.
      stage == SEND_PING_PROMPT || stage == SEND_QUEUE_PROMPT) {
    // Transmet les octets au modem sur sa liaison serie.
    sim900.write((uint8_t)27);
  }
  // Marque la session MQTT comme non disponible.
  ready = false;
  // Reinitialise le decodeur et la file avant reconnexion.
  resetParser();
  // Memorise l’instant courant pour le suivi des delais.
  lastByteAt = millis();
  // Passe a l’etape indiquee avec son delai maximal.
  setStage(BACKOFF, RETRY_MS);
  // Affiche les informations ou le diagnostic sur le moniteur serie.
  Serial.println(F("Reconnexion apres attente et silence serie."));
}

// Planifie une commande AT stockee en memoire programme.
void MqttController::sendAT(const __FlashStringHelper *command, Stage next, unsigned long timeout) {
  // Memorise l’etape qui a demande cette commande.
  pendingOrigin = stage;
  // Memorise l’etape a activer apres l’envoi de la commande.
  pendingStage = next;
  // Memorise le delai maximal de reponse a cette commande.
  pendingTimeout = timeout;
  // Attend cinq secondes apres CIPSHUT et deux secondes sinon.
  pendingDelay = stage == SHUT_IP ? 5000UL : 2000UL;
  // Conserve le pointeur de la commande en memoire programme.
  pendingFlash = command;
  // Indique que la commande provient de la memoire programme.
  pendingIsFlash = true;
  // Passe a l’etape indiquee avec son delai maximal.
  setStage(WAIT_COMMAND, 0);
}

// Planifie une commande AT construite dans un tampon RAM.
void MqttController::sendDynamic(const char *command, Stage next, unsigned long timeout) {
  // Memorise l’etape qui a demande cette commande.
  pendingOrigin = stage;
  // Memorise l’etape a activer apres l’envoi de la commande.
  pendingStage = next;
  // Memorise le delai maximal de reponse a cette commande.
  pendingTimeout = timeout;
  // Attend cinq secondes apres CIPSHUT et deux secondes sinon.
  pendingDelay = stage == SHUT_IP ? 5000UL : 2000UL;
  // Copie la commande en limitant la taille ecrite.
  strncpy(pendingText, command, sizeof(pendingText) - 1);
  // Garantit la terminaison de la chaine dans le tampon.
  pendingText[sizeof(pendingText) - 1] = '\0';
  // Indique que la commande provient du tampon RAM.
  pendingIsFlash = false;
  // Passe a l’etape indiquee avec son delai maximal.
  setStage(WAIT_COMMAND, 0);
}

// Envoie au modem la commande AT en attente.
void MqttController::executePendingCommand() {
  // Passe a l’etape indiquee avec son delai maximal.
  setStage(pendingStage, pendingTimeout);
  // Affiche les informations ou le diagnostic sur le moniteur serie.
  Serial.print(F("AT> "));
  // Choisit le stockage de la commande AT a envoyer.
  if (pendingIsFlash) {
    // Affiche les informations ou le diagnostic sur le moniteur serie.
    Serial.println(pendingFlash);
    // Envoie au modem la commande stockee en memoire programme.
    sim900.println(pendingFlash);
  // Poursuit le traitement de l’expression ou du bloc en cours.
  } else {
    // Affiche les informations ou le diagnostic sur le moniteur serie.
    Serial.println(pendingText);
    // Envoie au modem la commande construite dans le tampon RAM.
    sim900.println(pendingText);
  }
}

// Prepare CIPSEND pour transmettre la longueur indiquee.
void MqttController::requestSend(uint8_t length, Stage next) {
  // Declare les variables de cette etape : command[24].
  char command[24];
  // Retient le nombre d’octets que le modem devra accepter.
  expectedSend = length;
  // Construit une chaine formatee sans depasser le tampon indique.
  snprintf(command, sizeof(command), "AT+CIPSEND=%u", (unsigned)length);
  // Planifie l’envoi de la commande AT construite dynamiquement.
  sendDynamic(command, next, 10000UL);
}

// Prepare la connexion MQTT au broker.
void MqttController::beginConnect() {
  // Efface toute ancienne confirmation CONNACK.
  gotConnack = false;
  // Demande au modem de preparer l’envoi du paquet de cette taille.
  requestSend(packetSize(12 + sizeof(MQTT_CLIENT_ID) - 1), SEND_CONNECT_PROMPT);
}

// Prepare l’abonnement MQTT au topic de commande.
void MqttController::beginSubscribe() {
  // Efface toute ancienne confirmation SUBACK.
  gotSuback = false;
  // Demande au modem de preparer l’envoi du paquet de cette taille.
  requestSend(packetSize(5 + sizeof(MQTT_TOPIC) - 1), SEND_SUB_PROMPT);
}

// Prepare le ping MQTT pour maintenir la session.
void MqttController::beginPing() {
  // Efface toute ancienne reponse PINGRESP.
  gotPingresp = false;
  // Demande au modem de preparer l’envoi du paquet de cette taille.
  requestSend(2, SEND_PING_PROMPT);
}

// Le bit 7 signale qu'un autre octet de longueur suit (MQTT 3.1.1, 2.2.3).
uint8_t MqttController::startPacket(uint8_t header, uint8_t remaining) {
  packet[0] = header;
  if (remaining < 128) {
    packet[1] = remaining;
    return 2;
  }
  packet[1] = (remaining & 0x7F) | 0x80;
  packet[2] = remaining >> 7;
  return 3;
}

// Assemble le statut une seule fois. La taille annoncee par CIPSEND est celle du paquet emis.
uint8_t MqttController::buildStatusPacket(bool on) {
  static const char prefix[] = "{\"equipmentId\":\"" EQUIPMENT_ID "\",\"status\":\"";
  static const char suffix[] = "\",\"result\":\"accepted\"}";
  const uint8_t topicSize = sizeof(MQTT_STATUS_TOPIC) - 1;
  const uint8_t prefixSize = sizeof(prefix) - 1;
  const uint8_t suffixSize = sizeof(suffix) - 1;
  // Deux octets pour la taille du topic, deux pour le Packet ID. OFF est le cas le plus long.
  static_assert(packetSize(4 + sizeof(MQTT_STATUS_TOPIC) - 1 + prefixSize + 3 + suffixSize) <= TX_MAX,
                "Statut MQTT trop long pour le tampon");
  const uint8_t statusSize = on ? 2 : 3;
  uint8_t n = startPacket(0x32, 4 + topicSize + prefixSize + statusSize + suffixSize);
  packet[n++] = 0;
  packet[n++] = topicSize;
  memcpy(packet + n, MQTT_STATUS_TOPIC, topicSize);
  n += topicSize;
  packet[n++] = highByte(inFlightStatusId);
  packet[n++] = lowByte(inFlightStatusId);
  memcpy(packet + n, prefix, prefixSize);
  n += prefixSize;
  memcpy(packet + n, on ? "ON" : "OFF", statusSize);
  n += statusSize;
  memcpy(packet + n, suffix, suffixSize);
  n += suffixSize;
  return n;
}

// Prepare le premier element de la file MQTT pour transmission.
void MqttController::beginQueuedSend() {
  uint8_t length = 4;  // Longueur d'un PUBACK.
  if (outgoing[0].kind == SEND_RESULT) {
    inFlightStatusId = nextStatusId++;  // Identifiant du paquet, distinct de celui de la carte.
    if (nextStatusId == 0) nextStatusId = 1;
    gotStatusPuback = false;
    length = buildStatusPacket(outgoing[0].packetId != 0);
  }
  requestSend(length, SEND_QUEUE_PROMPT);
}

// Construit puis transmet le paquet adapte a l’etape courante.
void MqttController::sendMqttPacket(Stage prompt) {
  // Initialise l’index d’ecriture et declare la longueur temporaire.
  uint8_t n = 0, length;
  // Verifie la condition « prompt == SEND_CONNECT_PROMPT » avant de continuer.
  if (prompt == SEND_CONNECT_PROMPT) {
    // Calcule la longueur de l’identifiant client MQTT.
    length = strlen(MQTT_CLIENT_ID);
    // Ajoute les champs indiques au paquet MQTT et avance son index.
    n = startPacket(0x10, 12 + length);
    // Ajoute les champs indiques au paquet MQTT et avance son index.
    packet[n++] = 0; packet[n++] = 4;
    // Ajoute les champs indiques au paquet MQTT et avance son index.
    packet[n++] = 'M'; packet[n++] = 'Q'; packet[n++] = 'T'; packet[n++] = 'T';
    // Ajoute les champs indiques au paquet MQTT et avance son index.
    packet[n++] = 4; packet[n++] = 2; packet[n++] = 0; packet[n++] = 90;
    // Ajoute les champs indiques au paquet MQTT et avance son index.
    packet[n++] = 0; packet[n++] = length;
    // Copie les octets indiques dans le paquet MQTT en construction.
    memcpy(packet + n, MQTT_CLIENT_ID, length); n += length;
    // Passe a l’etape indiquee avec son delai maximal.
    setStage(SEND_CONNECT_DONE, 45000UL);
  // Actualise la valeur de « } else if (prompt » pour le traitement en cours.
  } else if (prompt == SEND_SUB_PROMPT) {
    // Calcule la longueur du topic de commande MQTT.
    length = strlen(MQTT_TOPIC);
    // Ajoute les champs indiques au paquet MQTT et avance son index.
    n = startPacket(0x82, 5 + length);
    // Ajoute les champs indiques au paquet MQTT et avance son index.
    packet[n++] = 0; packet[n++] = 1; packet[n++] = 0; packet[n++] = length;
    // Copie les octets indiques dans le paquet MQTT en construction.
    memcpy(packet + n, MQTT_TOPIC, length); n += length; packet[n++] = 1;
    // Passe a l’etape indiquee avec son delai maximal.
    setStage(SEND_SUB_DONE, 45000UL);
  // Actualise la valeur de « } else if (prompt » pour le traitement en cours.
  } else if (prompt == SEND_PING_PROMPT) {
    // Ajoute les champs indiques au paquet MQTT et avance son index.
    packet[n++] = 0xC0; packet[n++] = 0;
    // Passe a l’etape indiquee avec son delai maximal.
    setStage(SEND_PING_DONE, 45000UL);
  // Poursuit le traitement de l’expression ou du bloc en cours.
  } else {
    // Verifie la condition « queueCount == 0 » avant de continuer.
    if (queueCount == 0) { fail(F("File MQTT vide")); return; }
    // Traite la confirmation MQTT presente en tete de file.
    if (outgoing[0].kind == SEND_PUBACK) {
      // Ajoute les champs indiques au paquet MQTT et avance son index.
      packet[n++] = 0x40; packet[n++] = 2;
      // Ajoute les champs indiques au paquet MQTT et avance son index.
      packet[n++] = highByte(outgoing[0].packetId);
      // Ajoute les champs indiques au paquet MQTT et avance son index.
      packet[n++] = lowByte(outgoing[0].packetId);
    // Traite le resultat de commande present en tete de file.
    } else if (outgoing[0].kind == SEND_RESULT) {
      // Le paquet de statut est deja dans packet, prepare avant AT+CIPSEND.
      n = expectedSend;
    // Poursuit le traitement de l’expression ou du bloc en cours.
    } else {
      // Signale cette erreur et programme la reconnexion.
      fail(F("Element file MQTT invalide")); return;
    }
    // Passe a l’etape indiquee avec son delai maximal.
    setStage(SEND_QUEUE_DONE, 45000UL);
  }
  // Affiche les informations ou le diagnostic sur le moniteur serie.
  Serial.print(F("Envoi MQTT, octets : ")); Serial.println(n);
  // Transmet les octets au modem sur sa liaison serie.
  sim900.write(packet, n);
  // Memorise l’instant courant pour le suivi des delais.
  lastMqttTx = millis();
}

// Traite un paquet MQTT complet suivant son type.
void MqttController::handleMqtt() {
  // Reconnait une reponse MQTT CONNACK de connexion.
  if (mqttHeader == 0x20 && mqttLength == 2) {
    // Verifie les champs de la confirmation recue.
    if (payload[0] == 0 && payload[1] == 0) { gotConnack = true; Serial.println(F("CONNACK OK")); }
    // Execute le traitement alternatif si la condition precedente est fausse.
    else fail(F("CONNACK refuse ou invalide"));
  // Reconnait une reponse MQTT SUBACK d’abonnement.
  } else if (mqttHeader == 0x90 && mqttLength == 3) {
    // Verifie les champs de la confirmation recue.
    if (payload[0] == 0 && payload[1] == 1 && payload[2] <= 1 &&
        // Declare la session prete apres confirmation de l’abonnement.
        (stage == SEND_SUB_DONE || stage == WAIT_SUBACK)) {
      // Actualise la valeur de « gotSuback » pour le traitement en cours.
      gotSuback = true; ready = true;
      // Affiche les informations ou le diagnostic sur le moniteur serie.
      Serial.println(payload[2] == 1 ? F("SUBACK : QoS 1 accepte") : F("SUBACK : QoS 0 seulement, fiabilite reduite"));
    }
    // Execute le traitement alternatif si la condition precedente est fausse.
    else fail(F("SUBACK refuse ou invalide"));
  // Reconnait la reponse MQTT au ping.
  } else if (mqttHeader == 0xD0 && mqttLength == 0) {
    // Actualise la valeur de « gotPingresp » pour le traitement en cours.
    gotPingresp = true;
    // Affiche les informations ou le diagnostic sur le moniteur serie.
    Serial.println(F("PINGRESP OK"));
  // Reconnait une confirmation MQTT PUBACK.
  } else if (mqttHeader == 0x40 && mqttLength == 2) {
    // Declare les variables de cette etape : ackId = ((uint16_t)payload[0] << 8) | payload[1].
    uint16_t ackId = ((uint16_t)payload[0] << 8) | payload[1];
    // Passe a l’etape suivante apres l’envoi de l’element de file.
    if ((stage == SEND_QUEUE_DONE || stage == WAIT_STATE_ACK) &&
        // Complete la condition commencee sur la ligne precedente.
        inFlightStatusId != 0 && ackId == inFlightStatusId) {
      // Actualise la valeur de « gotStatusPuback » pour le traitement en cours.
      gotStatusPuback = true;
      // Affiche les informations ou le diagnostic sur le moniteur serie.
      Serial.println(F("PUBACK broker : statut recu"));
    // Poursuit le traitement de l’expression ou du bloc en cours.
    } else {
      // Affiche les informations ou le diagnostic sur le moniteur serie.
      Serial.println(F("PUBACK inattendu ignore"));
    }
  // Reconnait un message MQTT PUBLISH.
  } else if ((mqttHeader & 0xF0) == 0x30 && mqttLength >= 2) {
    // Verifie la condition « !ready » avant de continuer.
    if (!ready) { fail(F("PUBLISH avant abonnement")); return; }
    // Declare les variables de cette etape : qos = (mqttHeader >> 1) & 0x03.
    uint8_t qos = (mqttHeader >> 1) & 0x03;
    // Refuse un niveau de qualite de service non implemente.
    if (qos > 1) { fail(F("PUBLISH QoS non supporte")); return; }
    // Declare les variables de cette etape : topicLength = ((uint16_t)payload[0] << 8) | payload[1].
    uint16_t topicLength = ((uint16_t)payload[0] << 8) | payload[1];
    // Verifie les limites de longueur du topic dans le paquet.
    if (topicLength == 0 || (uint32_t)topicLength + 2 + (qos ? 2 : 0) > mqttLength) { fail(F("PUBLISH invalide")); return; }
    // Toute la trame a ete consommee, sans conserver ni interpreter un JSON tronque.
    if (mqttLength > RX_MAX) {
      if (qos == 1) {
        if (!skippedPacketId) { fail(F("Packet ID nul")); return; }
        if (!queueItem(SEND_PUBACK, skippedPacketId)) { fail(F("File MQTT pleine")); return; }
      }
      Serial.print(F("PUBLISH ignore, longueur restante = "));
      Serial.println(mqttLength);
      return;
    }
    // Declare les variables de cette etape : position = 2 + topicLength.
    uint16_t position = 2 + topicLength;
    // Declare les variables de cette etape : packetId = 0.
    uint16_t packetId = 0;
    // Traite l’identifiant et la confirmation requis en QoS 1.
    if (qos == 1) {
      // Manipule les octets du message MQTT en cours.
      packetId = ((uint16_t)payload[position] << 8) | payload[position + 1];
      // Actualise la valeur de « position + » pour le traitement en cours.
      position += 2;
      // Refuse un identifiant de paquet MQTT nul.
      if (packetId == 0) { fail(F("Packet ID nul")); return; }
    }
    // Verifie que le topic et le contenu correspondent a une commande attendue.
    const bool topicOk = matchesCommandTopic(payload + 2, topicLength);
    EquipmentCommand::Value command = EquipmentCommand::InvalidCommand;
    if (topicOk && !(mqttHeader & 1)) {
      command = EquipmentCommand::parse(payload + position, (uint8_t)(mqttLength - position));
    }
    // Acquitter le transport QoS 1 meme si la commande vise une autre carte.
    const bool forThisCard = EquipmentCommand::isForThisCard(command);
    uint8_t needed = (qos == 1 ? 1 : 0) + (forThisCard ? 1 : 0);
    // Verifie que toutes les actions a ajouter tiennent dans la file.
    if (QUEUE_CAPACITY - queueCount < needed) { fail(F("File MQTT pleine, commande non confirmee")); return; }
    // Traite l’identifiant et la confirmation requis en QoS 1.
    if (qos == 1) queueItem(SEND_PUBACK, packetId);
    // Ignore les messages MQTT conserves par le broker.
    if (mqttHeader & 1) { Serial.println(F("Message retained ignore")); return; }
    // Verifie que le topic et le contenu correspondent a une commande attendue.
    if (!topicOk) { Serial.println(F("Topic non attendu")); return; }
    // Affiche les informations ou le diagnostic sur le moniteur serie.
    Serial.print(F("JSON : "));
    // Affiche les informations ou le diagnostic sur le moniteur serie.
    Serial.write(payload + position, mqttLength - position); Serial.println();
    if (command == EquipmentCommand::OtherEquipment) {
      Serial.println(F("Commande ignoree : equipmentId different"));
      return;
    }
    if (!forThisCard) { Serial.println(F("Commande refusee : JSON invalide, verifier equipmentId et command (ON/OFF)")); return; }
    // Seule une commande valide a destination de cette carte rejoint la file LED.
    const bool on = command == EquipmentCommand::LedOn;
    queueItem(LED_COMMAND, on ? 1 : 0);
    Serial.println(on ? F("ON en attente de traitement") : F("OFF en attente de traitement"));
  }
}

// Applique a la LED la commande MQTT en tete de file.
void MqttController::processLedCommand() {
  // Extrait l'etat demande : vrai pour ON, faux pour OFF.
  bool on = outgoing[0].packetId != 0;
  // Modifie directement la sortie de l'Arduino.
  led.set(on);
  // Affiche l'etat demande sur le moniteur serie.
  Serial.println(on ? F("LED = ON") : F("LED = OFF"));
  // Conserve l'etat applique pour la publication, meme si un autre ordre arrive.
  outgoing[0].kind = SEND_RESULT;
}

// Reconstitue les paquets MQTT octet par octet.
void MqttController::feedMqtt(uint8_t byteValue) {
  mqttLastByte = millis();
  if (mqttPhase == 0) {
    mqttHeader = byteValue;
    mqttLength = 0;
    mqttPosition = 0;
    lengthShift = 0;
    skippedPacketId = 0;
    mqttPhase = 1;
    return;
  }
  if (mqttPhase == 1) {
    // Une longueur MQTT peut etre repartie sur plusieurs blocs +IPD du SIM900.
    mqttLength |= (uint32_t)(byteValue & 0x7F) << lengthShift;
    if (byteValue & 0x80) {
      if (lengthShift == 21) { fail(F("Longueur MQTT invalide")); return; }
      lengthShift += 7;
      return;
    }
    if (lengthShift && !byteValue) { fail(F("Longueur MQTT non canonique")); return; }
    if (mqttLength > RX_MAX && (mqttHeader & 0xF0) != 0x30) {
      fail(F("Paquet de controle MQTT invalide"));
      return;
    }
    if (mqttLength == 0) { mqttPhase = 0; handleMqtt(); }
    else mqttPhase = 2;
    return;
  }
  if (mqttLength <= RX_MAX || mqttPosition < 2) {
    payload[mqttPosition] = byteValue;
  } else if ((mqttHeader & 0x06) == 0x02) {
    // Hors tampon, seuls le nombre d'octets du topic et le Packet ID QoS 1 sont utiles.
    const uint32_t idAt = 2UL + (((uint16_t)payload[0] << 8) | payload[1]);
    if (mqttPosition == idAt) skippedPacketId = (uint16_t)byteValue << 8;
    if (mqttPosition == idAt + 1) skippedPacketId |= byteValue;
  }
  if (++mqttPosition == mqttLength) { mqttPhase = 0; handleMqtt(); }
}

// Verifie qu’une chaine est une adresse IPv4 non nulle.
bool MqttController::validIp(const char *s) {
  // Conserve le debut du texte pour verifier l’adresse complete.
  const char *original = s;
  // Initialise le compteur des composantes de l’adresse IPv4.
  uint8_t parts = 0;
  // Repete le traitement tant que la condition indiquee est vraie.
  while (*s) {
    // Verifie la condition « *s < '0' || *s > '9' » avant de continuer.
    if (*s < '0' || *s > '9') return false;
    // Declare les variables de cette etape : value = 0.
    unsigned value = 0; uint8_t digits = 0;
    // Repete le traitement tant que la condition indiquee est vraie.
    while (*s >= '0' && *s <= '9') { value = value * 10 + (*s++ - '0'); if (++digits > 3) return false; }
    // Verifie la condition « value > 255 » avant de continuer.
    if (value > 255) return false;
    // Compte la composante IPv4 qui vient d’etre analysee.
    parts++;
    // Verifie la condition « !*s » avant de continuer.
    if (!*s) break;
    // Verifie la condition « *s++ != '.' » avant de continuer.
    if (*s++ != '.') return false;
  }
  // Accepte quatre composantes et refuse l’adresse nulle 0.0.0.0.
  return parts == 4 && strcmp(original, "0.0.0.0") != 0;
}

// Analyse une ligne de reponse ou notification du modem.
void MqttController::handleLine(char *s) {
  // Ignore les espaces au debut de la ligne du modem.
  while (*s == ' ') s++;
  // Retire les espaces situes a la fin de la ligne.
  size_t len = strlen(s); while (len && s[len - 1] == ' ') s[--len] = '\0';
  // Ignore une ligne vide.
  if (!*s) return;
  // Affiche les informations ou le diagnostic sur le moniteur serie.
  Serial.print(F("SIM> ")); Serial.println(s);
  // Ignore les lignes pendant la periode d’attente avant reconnexion.
  if (stage == BACKOFF) return;
  // Traite la fermeture de l’ancien contexte IP.
  if ((stage == SHUT_IP || (stage == WAIT_COMMAND && pendingOrigin == SHUT_IP)) &&
      // Detecte la fermeture de la connexion TCP.
      !strcmp(s, "CLOSED")) return;
  // Detecte la desactivation du contexte de donnees mobile.
  if (strstr(s, "PDP DEACT") || strstr(s, "+PDP: DEACT")) {
    // Verifie la condition « (stage >= AT_SYNC && stage <= SHUT_IP » avant de continuer.
    if ((stage >= AT_SYNC && stage <= SHUT_IP) ||
        // Attend le delai requis avant d’envoyer la prochaine commande AT.
        (stage == WAIT_COMMAND && pendingOrigin >= AT_SYNC && pendingOrigin <= SHUT_IP)) {
      // Affiche les informations ou le diagnostic sur le moniteur serie.
      Serial.println(F("Ancien contexte PDP inactif : initialisation continue"));
      // Termine ici le traitement de cette fonction.
      return;
    }
    // Signale cette erreur et programme la reconnexion.
    fail(F("PDP desactive pendant activation ou connexion")); return;
  }
  // Detecte la fermeture de la connexion TCP.
  if (!strcmp(s, "CLOSED")) { fail(F("Connexion TCP fermee")); return; }
  // Detecte une erreur signalee par le modem.
  if (strstr(s, "ERROR") || strstr(s, "FAIL")) { fail(F("Le modem a signale une erreur")); return; }
  // Verifie la disponibilite de la carte SIM.
  if (stage == SIM_READY && !strcmp(s, "+CPIN: READY")) sawSim = true;
  // Verifie la condition « (stage == GSM_REG && !strncmp(s, "+CREG:", 6 » avant de continuer.
  if ((stage == GSM_REG && !strncmp(s, "+CREG:", 6)) ||
      // Actualise la valeur de « (stage » pour le traitement en cours.
      (stage == GPRS_REG && !strncmp(s, "+CGREG:", 7))) {
    // Recherche la virgule precedant le statut d’enregistrement reseau.
    const char *comma = strchr(s, ',');
    // Verifie la condition « comma » avant de continuer.
    if (comma) {
      // Declare le pointeur qui recevra la fin du nombre analyse.
      char *end;
      // Convertit le code d’enregistrement reseau apres la virgule.
      long registration = strtol(comma + 1, &end, 10);
      // Verifie la condition « end != comma + 1 && (registration == 1 || registration == 5 » avant de continuer.
      if (end != comma + 1 && (registration == 1 || registration == 5)) sawRegistered = true;
    }
  }
  // Verifie le rattachement au service GPRS.
  if (stage == ATTACHED && !strcmp(s, "+CGATT: 1")) sawAttached = true;
  // Memorise et affiche l’adresse IP obtenue.
  if (stage == GET_IP && validIp(s)) { sawIp = true; Serial.print(F("IP : ")); Serial.println(s); }
  // Traite la fermeture de l’ancien contexte IP.
  if (stage == SHUT_IP && !strcmp(s, "SHUT OK")) { sendAT(F("AT+CIPMUX=0"), SINGLE_IP, 5000); return; }
  // Demarre la connexion TCP apres reception d’une adresse IP valide.
  if (stage == GET_IP && sawIp) {
    // Construit une chaine formatee sans depasser le tampon indique.
    char cmd[90]; snprintf(cmd, sizeof(cmd), "AT+CIPSTART=\"TCP\",\"%s\",\"1883\"", MQTT_BROKER);
    // Planifie l’envoi de la commande AT construite dynamiquement.
    sendDynamic(cmd, START_TCP, 45000UL); return;
  }
  // Prepare la connexion MQTT quand TCP est etabli.
  if (stage == START_TCP && !strcmp(s, "CONNECT OK")) { Serial.println(F("TCP CONNECTE")); beginConnect(); return; }
  // Passe a l’etape suivante apres l’envoi de l’element de file.
  if ((stage == SEND_CONNECT_DONE || stage == SEND_SUB_DONE || stage == SEND_PING_DONE || stage == SEND_QUEUE_DONE) &&
      // Reconnait la confirmation d’envoi fournie par le modem.
      !strncmp(s, "DATA ACCEPT:", 12)) {
    // Declare le pointeur qui recevra la fin du nombre analyse.
    char *end;
    // Lit le nombre d’octets accepts indique apres DATA ACCEPT.
    long accepted = strtol(s + 12, &end, 10);
    // Controle que le modem a accepte le nombre d’octets attendu.
    if (end == s + 12 || *end != '\0' || accepted != expectedSend) {
      // Signale cette erreur et programme la reconnexion.
      fail(F("DATA ACCEPT : taille invalide")); return;
    }
    // Affiche les informations ou le diagnostic sur le moniteur serie.
    Serial.println(F("Donnees acceptees par le SIM900"));
    // Passe a l’etape suivante apres l’envoi de l’element de file.
    if (stage == SEND_QUEUE_DONE) {
      // Verifie la condition « queueCount == 0 » avant de continuer.
      if (queueCount == 0) { fail(F("File MQTT invalide")); return; }
      // Traite la confirmation MQTT presente en tete de file.
      if (outgoing[0].kind == SEND_PUBACK) {
        // Affiche les informations ou le diagnostic sur le moniteur serie.
        Serial.println(F("PUBACK accepte par le modem"));
        // Parcourt les elements indiques pour appliquer le traitement.
        for (uint8_t index = 1; index < queueCount; index++) outgoing[index - 1] = outgoing[index];
        // Retire logiquement un element de la file.
        queueCount--;
        // Passe a l’etape indiquee avec son delai maximal.
        setStage(ONLINE, 0);
      // Poursuit le traitement de l’expression ou du bloc en cours.
      } else {
        // Affiche les informations ou le diagnostic sur le moniteur serie.
        Serial.println(F("Attente PUBACK broker pour statut"));
        // Passe a l’etape indiquee avec son delai maximal.
        setStage(WAIT_STATE_ACK, MQTT_ACK_MS);
      }
    }
    // Evalue cette autre condition lorsque la precedente est fausse.
    else if (stage == SEND_CONNECT_DONE) setStage(WAIT_CONNACK, MQTT_ACK_MS);
    // Evalue cette autre condition lorsque la precedente est fausse.
    else if (stage == SEND_SUB_DONE) setStage(WAIT_SUBACK, MQTT_ACK_MS);
    // Execute le traitement alternatif si la condition precedente est fausse.
    else setStage(WAIT_PINGRESP, MQTT_ACK_MS);
    // Termine ici le traitement de cette fonction.
    return;
  }
  // Ignore les lignes qui ne terminent pas la commande par OK.
  if (strcmp(s, "OK")) return;
  // Selectionne la transition selon l’etape courante.
  switch (stage) {
    // Apres OK a cette etape, programme la commande ATE0.
    case AT_SYNC: sendAT(F("ATE0"), ECHO_OFF, 5000); break;
    // Apres OK a cette etape, programme la commande AT+CPIN?.
    case ECHO_OFF: sawSim = false; sendAT(F("AT+CPIN?"), SIM_READY, 5000); break;
    // Apres OK a cette etape, programme la commande AT+CREG?.
    case SIM_READY: if (!sawSim) fail(F("SIM non prete")); else { sawRegistered = false; sendAT(F("AT+CREG?"), GSM_REG, 8000); } break;
    // Apres OK a cette etape, programme la commande AT+CGREG?.
    case GSM_REG: if (!sawRegistered) fail(F("Reseau GSM non enregistre")); else { sawRegistered = false; sendAT(F("AT+CGREG?"), GPRS_REG, 8000); } break;
    // Apres OK a cette etape, programme la commande AT+CSQ.
    case GPRS_REG: if (!sawRegistered) fail(F("Reseau GPRS non enregistre")); else sendAT(F("AT+CSQ"), SIGNAL, 8000); break;
    // Apres OK a cette etape, programme la commande AT+CGATT?.
    case SIGNAL: sawAttached = false; sendAT(F("AT+CGATT?"), ATTACHED, 8000); break;
    // Apres OK a cette etape, programme la commande AT+CIPSHUT.
    case ATTACHED: if (!sawAttached) fail(F("GPRS non attache")); else sendAT(F("AT+CIPSHUT"), SHUT_IP, 30000UL); break;
    // Apres OK a cette etape, programme la commande AT+CIPMODE=0.
    case SINGLE_IP: sendAT(F("AT+CIPMODE=0"), NORMAL_MODE, 5000); break;
    // Apres OK a cette etape, programme la commande AT+CIPSPRT=1.
    case NORMAL_MODE: sendAT(F("AT+CIPSPRT=1"), SEND_PROMPT_MODE, 5000); break;
    // Apres OK a cette etape, programme la commande AT+CIPQSEND=1.
    case SEND_PROMPT_MODE: sendAT(F("AT+CIPQSEND=1"), QUICK_SEND, 5000); break;
    // Apres OK a cette etape, programme la commande AT+CIPRXGET=0.
    case QUICK_SEND: sendAT(F("AT+CIPRXGET=0"), AUTO_RX, 5000); break;
    // Apres OK a cette etape, programme la commande AT+CIPHEAD=1.
    case AUTO_RX: sendAT(F("AT+CIPHEAD=1"), IP_HEADER, 5000); break;
    // Apres OK a cette etape, programme la commande AT+CIPSRIP=0.
    case IP_HEADER: sendAT(F("AT+CIPSRIP=0"), NO_REMOTE_IP, 10000); break;
    // Apres OK a cette etape, programme la commande AT+CIPSHOWTP=0.
    case NO_REMOTE_IP: sendAT(F("AT+CIPSHOWTP=0"), NO_PROTOCOL, 10000); break;
    // Execute la transition correspondant a cette etape.
    case NO_PROTOCOL: {
      // Construit une chaine formatee sans depasser le tampon indique.
      char cmd[64]; snprintf(cmd, sizeof(cmd), "AT+CSTT=\"%s\",\"\",\"\"", MQTT_APN);
      // Planifie l’envoi de la commande AT construite dynamiquement.
      sendDynamic(cmd, SET_APN, 10000UL); break;
    }
    // Apres OK a cette etape, programme la commande AT+CIICR.
    case SET_APN: sendAT(F("AT+CIICR"), BRING_UP, 85000UL); break;
    // Apres OK a cette etape, programme la commande AT+CIFSR.
    case BRING_UP: sawIp = false; sendAT(F("AT+CIFSR"), GET_IP, 15000UL); break;
    // Ne change pas d’etat pour les autres cas.
    default: break;
  }
}

// Lit le port modem et distribue les donnees AT et MQTT.
void MqttController::pump() {
  // Detecte un debordement du tampon de reception serie.
  if (sim900.overflow()) { fail(F("Overflow serie SIM900")); }
  // Verifie ou lit les donnees disponibles sur le port du modem.
  while (sim900.available()) {
    // Declare les variables de cette etape : b = sim900.read().
    uint8_t b = sim900.read(); lastByteAt = millis();
    // Achemine les octets binaires IPD vers le decodeur MQTT.
    if (inRaw) {
      // Memorise l’instant courant pour le suivi des delais.
      rawLastByte = millis();
      // Verifie la condition « --rawRemaining == 0 » avant de continuer.
      if (--rawRemaining == 0) inRaw = false;
      // Poursuit le traitement de l’expression ou du bloc en cours.
      feedMqtt(b); continue;
    }
    // Teste les etapes en attente du prompt d’envoi du modem.
    if ((stage == SEND_CONNECT_PROMPT || stage == SEND_SUB_PROMPT || stage == SEND_PING_PROMPT || stage == SEND_QUEUE_PROMPT) && b == '>') {
      // Declare les variables de cette etape : prompt = stage.
      Stage prompt = stage; lineLen = 0; lineOverflow = false; sendMqttPacket(prompt); continue;
    }
    // Ignore le retour chariot dans les lignes AT.
    if (b == '\r') continue;
    // Termine et traite une ligne AT a la reception du saut de ligne.
    if (b == '\n') {
      // Verifie la condition « lineOverflow » avant de continuer.
      if (lineOverflow) { fail(F("Ligne modem trop longue")); return; }
      // Actualise la valeur de « line[lineLen] » pour le traitement en cours.
      line[lineLen] = '\0'; lineLen = 0; handleLine(line); continue;
    }
    // Verifie la condition « b == ':' && !lineOverflow && lineLen >= 5 » avant de continuer.
    if (b == ':' && !lineOverflow && lineLen >= 5) {
      // Actualise la valeur de « line[lineLen] » pour le traitement en cours.
      line[lineLen] = '\0'; char *h = line; while (*h == ' ') h++;
      // Reconnait l’en-tete qui annonce des donnees TCP entrantes.
      if (!strncmp(h, "+IPD,", 5)) {
        // Convertit en nombre le texte extrait de la reponse.
        char *end; unsigned long count = strtoul(h + 5, &end, 10);
        // Valide la taille annoncee par l’en-tete IPD.
        if (end == h + 5 || *end || count == 0 || count > 1460) { fail(F("Entete IPD invalide")); return; }
        // Memorise l’instant courant pour le suivi des delais.
        rawRemaining = (uint16_t)count; inRaw = true; rawLastByte = millis(); lineLen = 0; continue;
      }
    }
    // Verifie la condition « lineLen < sizeof(line » avant de continuer.
    if (lineLen < sizeof(line) - 1) line[lineLen++] = b;
    // Surveille le depassement de capacite du tampon de ligne.
    else lineOverflow = true;
  }
  // Interrompt le traitement si la trame IPD est incomplete trop longtemps.
  if (inRaw && millis() - rawLastByte > 5000UL) fail(F("Trame IPD incomplete"));
  // Interrompt le traitement si le paquet MQTT reste incomplet trop longtemps.
  if (mqttPhase && millis() - mqttLastByte > 10000UL) fail(F("Paquet MQTT incomplet"));
}

// Fait progresser la machine a etats sans attente active.
void MqttController::loop() {
  // Lit et traite les donnees disponibles sur le port du modem.
  pump();
  // Attend le delai de reconnexion avant une nouvelle initialisation.
  if (stage == BACKOFF) {
    // Verifie la condition « millis( » avant de continuer.
    if (millis() - stageSince >= timeoutMs && millis() - lastByteAt >= 3000UL) {
      // Affiche les informations ou le diagnostic sur le moniteur serie.
      resetParser(); Serial.println(F("Nouvelle initialisation")); sendAT(F("AT"), AT_SYNC, 5000UL);
    }
    // Termine ici le traitement de cette fonction.
    return;
  }
  // Attend le delai requis avant d’envoyer la prochaine commande AT.
  if (stage == WAIT_COMMAND) {
    // Verifie la condition « millis( » avant de continuer.
    if (millis() - stageSince >= pendingDelay) executePendingCommand();
    // Termine ici le traitement de cette fonction.
    return;
  }
  // Passe a l’abonnement apres confirmation de la connexion MQTT.
  if (stage == WAIT_CONNACK && gotConnack) { beginSubscribe(); return; }
  // Declare la session prete apres confirmation de l’abonnement.
  if (stage == WAIT_SUBACK && gotSuback) {
    // Passe a l’etape indiquee avec son delai maximal.
    ready = true; lastMqttTx = millis(); setStage(ONLINE, 0);
    // Affiche les informations ou le diagnostic sur le moniteur serie.
    Serial.println(F("SYSTEME PRET : MQTT SUBSCRIBE " MQTT_TOPIC)); return;
  }
  // Revient en ligne apres la reponse au ping MQTT.
  if (stage == WAIT_PINGRESP && gotPingresp) { setStage(ONLINE, 0); return; }
  // Traite ou signale l’attente de confirmation du statut publie.
  if (stage == WAIT_STATE_ACK && gotStatusPuback) {
    // Verifie la condition « queueCount == 0 || outgoing[0].kind != SEND_RESULT » avant de continuer.
    if (queueCount == 0 || outgoing[0].kind != SEND_RESULT) { fail(F("File de statut invalide")); return; }
    // Parcourt les elements indiques pour appliquer le traitement.
    for (uint8_t index = 1; index < queueCount; index++) outgoing[index - 1] = outgoing[index];
    // Actualise la valeur de « queueCount--; inFlightStatusId » pour le traitement en cours.
    queueCount--; inFlightStatusId = 0; gotStatusPuback = false;
    // Passe a l’etape indiquee avec son delai maximal.
    setStage(ONLINE, 0); return;
  }
  // Lance un ping quand l’intervalle de maintien est atteint.
  if (stage == ONLINE && millis() - lastMqttTx >= KEEPALIVE_SEND_MS) { Serial.println(F("PINGREQ")); beginPing(); return; }
  // Traite les actions en file pendant que la session est en ligne.
  if (stage == ONLINE && queueCount) {
    // Traite la commande de LED presente en tete de file.
    if (outgoing[0].kind == LED_COMMAND) {
      // Ne pas interrompre une trame SIM900 deja partiellement lue.
      // Verifie ou lit les donnees disponibles sur le port du modem.
      if (inRaw || mqttPhase || lineLen || sim900.available()) return;
      // Execute l’appel indique pour poursuivre le traitement.
      processLedCommand();
    // Execute l’appel indique pour poursuivre le traitement.
    } else beginQueuedSend();
    // Termine ici le traitement de cette fonction.
    return;
  }
  // Surveille le delai maximal des etapes de connexion.
  if (stage != ONLINE && timeoutMs && millis() - stageSince >= timeoutMs) {
    // Affiche les informations ou le diagnostic sur le moniteur serie.
    Serial.print(F("Etape timeout : ")); Serial.println((int)stage);
    // Verifie la condition « stage == NO_PROTOCOL » avant de continuer.
    if (stage == NO_PROTOCOL) Serial.println(F("Aucune confirmation de AT+CIPSHOWTP=0"));
    // Verifie la condition « stage == BRING_UP » avant de continuer.
    if (stage == BRING_UP) Serial.println(F("Aucune confirmation de AT+CIICR"));
    // Traite ou signale l’attente de confirmation du statut publie.
    if (stage == WAIT_STATE_ACK) Serial.println(F("PUBACK du statut absent"));
    // Signale cette erreur et programme la reconnexion.
    fail(F("Reponse attendue absente"));
  }
}
// Termine le bloc de compilation conditionnelle.
#endif
