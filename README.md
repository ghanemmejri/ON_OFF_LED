# ON_OFF_LED : commander la LED Arduino par SMS ou MQTT

Ce projet de test commande la LED intégrée d'un Arduino Uno à l'aide d'un module SIM900. Il reprend le principe du projet CV30 : un mode de communication est choisi à la compilation. Les modes SMS et MQTT ne fonctionnent pas simultanément.

## Matériel et câblage

- Arduino Uno avec la LED intégrée sur la broche D13 (`LED_BUILTIN`) : aucune LED externe n'est nécessaire.
- Module SIM900 avec carte SIM active et antenne.
- Relier TX du SIM900 à D7 de l'Uno et RX du SIM900 à D8 de l'Uno, en respectant les niveaux électriques de la carte SIM900 utilisée.
- Relier les masses du SIM900 et de l'Arduino.
- Alimenter le SIM900 avec une alimentation adaptée aux besoins de son module, y compris ses pointes de courant. La sortie 5 V de l'Uno peut être insuffisante.
- La communication avec le SIM900 est à 9600 bauds. Régler le moniteur série Arduino sur 115200 bauds.

## Ouvrir le projet

Conserver le nom de dossier `ON_OFF_LED` pour qu'il corresponde au fichier `ON_OFF_LED.ino`. Ouvrir ce fichier dans l'IDE Arduino, choisir la carte **Arduino Uno** et le port série correspondant. Avant de téléverser, renseigner les paramètres locaux décrits ci-dessous.

## Choisir le mode

Le projet est réglé sur SMS. Pour recevoir les commandes par téléphone, conserver cette ligne dans `Config.h`.

```cpp
#define COMMUNICATION_MODE MODE_SMS
```

Pour revenir à MQTT, remplacer cette ligne par la suivante.

```cpp
#define COMMUNICATION_MODE MODE_MQTT
```

Recompiler et téléverser après chaque changement.

## Configuration personnelle

Copier `Config.local.example.h` sous le nom `Config.local.h` dans le même dossier. Remplacer le numéro fictif pour les SMS et choisir un identifiant unique pour MQTT. Les exemples utilisent des valeurs de démonstration. Recompiler et téléverser après chaque modification.

```cpp
#define AUTHORIZED_NUMBER "+216XXXXXXXX"
#define EQUIPMENT_ID "00000000-0000-4000-8000-000000000001"
```

- `EQUIPMENT_ID` identifie la carte destinataire des commandes MQTT. Choisir une valeur distincte par carte, entre 1 et 40 caractères ASCII imprimables, sans espace, guillemet double ni barre oblique inverse. L'identifiant actif s'affiche au démarrage en mode MQTT.
- `MQTT_CLIENT_ID` identifie la connexion au broker. Par défaut, le projet ajoute le préfixe `LED_UNO_` à l'identifiant de la carte. Si tu le redéfinis dans le fichier local, choisis une valeur unique pour chaque client connecté, y compris MQTTBox.
- `AUTHORIZED_NUMBER` est le numéro du téléphone qui envoie les SMS, au format présenté par le SIM900, par exemple avec `+216`. Il est indépendant de `EQUIPMENT_ID`.
- Git ignore `Config.local.h`. Conserver les paramètres personnels dans ce fichier. Tant que le numéro fictif reste en place, la carte refuse les SMS de tout expéditeur réel.

## Test SMS

1. Téléverser en mode `MODE_SMS`. Régler le moniteur série sur 115200 bauds et attendre `SMS PRET`.
2. Depuis le téléphone configuré dans `AUTHORIZED_NUMBER`, envoyer un SMS au numéro de la SIM installée dans le SIM900.
3. Écrire uniquement `ON` ou `OFF` en majuscules sur une seule ligne, sans guillemets, JSON ni identifiant.

| SMS envoyé | Résultat sur la carte | Moniteur série |
| --- | --- | --- |
| `ON` | La LED s'allume. | `LED = ON` |
| `OFF` | La LED s'éteint. | `LED = OFF` |
| `on`, `ON OFF`, JSON ou autre texte | La LED conserve son état. | `SMS refuse` |
| SMS d'un autre numéro | La LED conserve son état. | `SMS ignore` |

Le numéro de la SIM destinataire détermine quelle carte reçoit le SMS. Le programme contrôle le numéro de l'expéditeur avant de lire l'ordre. Il tolère les espaces et tabulations en début et fin de message. La carte n'envoie aucune réponse par SMS.

Le SIM900 transmet normalement le corps en hexadécimal. Le décodeur de `SmsText.h` lit directement les commandes, y compris en UCS2. Si le SIM900 refuse le mode HEX, le programme essaie le mode texte IRA. Dans tous les cas, écrire le mot en clair sur le téléphone.

## Test MQTT

Au démarrage, vérifier que `MQTT UUID v2` et un exemple avec `command` apparaissent sur le moniteur série. Dans MQTTBox, utiliser `broker.emqx.io` sur le port `1883`. L'APN du SIM900 est `internet.tn`. Attendre `SYSTEME PRET` sur le moniteur série avant de publier. Utiliser un identifiant client MQTTBox différent de celui de la carte.

| Paramètre | Valeur |
| --- | --- |
| Filtre d'abonnement de l'Arduino | `equipment/+/command` |
| Topic de publication dans MQTTBox | `equipment/00000000-0000-4000-8000-000000000001/command` |
| Topic à écouter dans MQTTBox pour la réponse | `test66/status` |
| QoS | 1 |
| Retain | désactivé |

Le caractère `+` représente un niveau dans le filtre d'abonnement. Le code vérifie que ce niveau contient exactement `EQUIPMENT_ID` et que le champ JSON `equipmentId` correspond également. Choisir un identifiant sans `/`, `+` ni `#`. Sur un broker partagé, pour limiter le trafic reçu aux commandes de cette carte, on peut aussi définir `MQTT_TOPIC` comme `"equipment/" EQUIPMENT_ID "/command"`. Le topic de publication reste le même.

Le mode MQTT exige un JSON avec exactement deux champs texte, `equipmentId` et `command`. Envoyer ce message pour allumer la LED.

```json
{"equipmentId":"00000000-0000-4000-8000-000000000001","command":"ON"}
```

Une fois le statut reçu, envoyer ce message sur le même topic pour vérifier le filtrage. La LED doit rester allumée et cette carte ne publie aucun résultat.

```json
{"equipmentId":"999","command":"OFF"}
```

Pour éteindre la LED, envoyer la commande suivante.

```json
{"equipmentId":"00000000-0000-4000-8000-000000000001","command":"OFF"}
```

Le décodeur accepte une longueur restante de 192 octets. Avec le topic de 54 octets ci-dessus et les 4 octets de champs MQTT en QoS 1, il reste 134 octets pour le JSON. Les commandes compactes ON et OFF en occupent respectivement 69 et 70. La carte lit un PUBLISH plus grand jusqu'au bout, l'ignore et peut lire le paquet suivant. Un nom de champ inconnu, un ID numérique sans guillemets ou un champ répété entraîne aussi un refus. Voir les sections 2.2.3 et 4.7 de la [norme MQTT 3.1.1](https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/os/mqtt-v3.1.1-os.html).

La carte reçoit les ordres dans `command` et réserve `status` à la réponse sur `test66/status`. Un ordre qui utilise l'ancien champ `status` est refusé. Après l'extinction, chercher ce message.

```json
{"equipmentId":"00000000-0000-4000-8000-000000000001","status":"OFF","result":"accepted"}
```

L'accusé de réception MQTT QoS 1 est envoyé même pour un autre identifiant. Seule la carte destinataire doit produire le résultat applicatif. QoS 1 peut entraîner des doublons et la connexion peut être interrompue.

Le broker de démonstration est public. L'identifiant sert à sélectionner la carte. Toute personne qui le connaît peut aussi lui envoyer une commande. Ce montage est destiné aux essais de LED.

## Vérification

Les tests réels nécessitent une carte SIM opérationnelle, une alimentation stable et le matériel. La compilation seule ne valide pas la réception des SMS ou la connexion MQTT.
