#ifndef ON_OFF_LED_LOCAL_H
#define ON_OFF_LED_LOCAL_H

// Copier vers Config.local.h puis saisir ses propres valeurs.
#ifndef AUTHORIZED_NUMBER
#define AUTHORIZED_NUMBER "+216XXXXXXXX"  // Numero qui envoie les SMS.
#endif
#ifndef EQUIPMENT_ID
#define EQUIPMENT_ID "00000000-0000-4000-8000-000000000001"  // Identifiant MQTT a remplacer.
#endif
// Facultatif : par defaut, le client MQTT s'appelle LED_UNO_ suivi de EQUIPMENT_ID.
// #define MQTT_CLIENT_ID "LED_IDENTIFIANT_UNIQUE"

#endif
