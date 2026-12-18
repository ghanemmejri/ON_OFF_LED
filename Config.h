#ifndef ON_OFF_LED_CONFIG_H  // Evite plusieurs inclusions.
#define ON_OFF_LED_CONFIG_H

#define MODE_SMS 1  // Identifiant du mode SMS.
#define MODE_MQTT 2  // Identifiant du mode MQTT.

#ifndef COMMUNICATION_MODE
#define COMMUNICATION_MODE MODE_SMS  // Choisir MODE_SMS ou MODE_MQTT.
#endif

#if COMMUNICATION_MODE != MODE_SMS && COMMUNICATION_MODE != MODE_MQTT
#error "COMMUNICATION_MODE doit etre MODE_SMS ou MODE_MQTT"
#endif

#define SIM900_RX_PIN 7  // D7 recoit les donnees TX du SIM900.
#define SIM900_TX_PIN 8  // D8 transmet les donnees vers RX du SIM900.

// Charger les valeurs personnelles si le fichier local existe.
#if defined(__has_include)
#if __has_include("Config.local.h")
#include "Config.local.h"
#endif
#endif

#define MQTT_APN "internet.tn"  // APN de la carte SIM du modem.
#define MQTT_BROKER "broker.emqx.io"  // Broker public de demonstration.
#ifndef MQTT_TOPIC
// Filtre d'abonnement. Le niveau + doit contenir EQUIPMENT_ID dans le topic recu.
#define MQTT_TOPIC "equipment/+/command"
#endif
#ifndef MQTT_STATUS_TOPIC
#define MQTT_STATUS_TOPIC "test66/status"  // Topic de publication des resultats.
#endif
// Identifiant MQTT. En SMS, le numero de la SIM designe la carte.
#ifndef EQUIPMENT_ID
#define EQUIPMENT_ID "00000000-0000-4000-8000-000000000001"  // Doit correspondre exactement au champ JSON equipmentId.
#endif

#ifndef MQTT_CLIENT_ID
#define MQTT_CLIENT_ID "LED_UNO_" EQUIPMENT_ID  // Une session MQTT par carte.
#endif

#ifndef AUTHORIZED_NUMBER
#define AUTHORIZED_NUMBER "+216XXXXXXXX"  // Numero autorise, a personnaliser.
#endif

#endif  // Termine la protection contre les inclusions multiples.
