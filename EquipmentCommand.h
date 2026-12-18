#ifndef ON_OFF_LED_EQUIPMENT_COMMAND_H
#define ON_OFF_LED_EQUIPMENT_COMMAND_H

#include "Config.h"  // Identifiant de la carte destinataire des commandes MQTT.
#include <stdint.h>
#include <string.h>

namespace EquipmentCommand {
// Seuls LedOn et LedOff autorisent un changement de la sortie.
enum Value : uint8_t { InvalidCommand, OtherEquipment, LedOff, LedOn };

namespace detail {
// Un ID simple s'insere dans le JSON sans echappement, y compris les zeros initiaux.
constexpr bool validId(const char *id, size_t size) {
  return size == 0 || (*id >= '!' && *id <= '~' && *id != '"' && *id != '\\' &&
                       validId(id + 1, size - 1));
}

static_assert(sizeof(EQUIPMENT_ID) > 1 && sizeof(EQUIPMENT_ID) <= 41 &&
              validId(EQUIPMENT_ID, sizeof(EQUIPMENT_ID) - 1),
              "EQUIPMENT_ID : 1 a 40 caracteres ASCII sans espace, guillemet ni antislash");

// Une tranche du message reste valide le temps de la lecture, sans copie en RAM.
struct JsonText {
  const uint8_t *start;
  uint8_t size;

  bool equals(const char *value) const {
    return size == strlen(value) && memcmp(start, value, size) == 0;
  }
};

// Lecture bornee, sans allocation dynamique ni besoin d'un octet NUL final.
struct JsonReader {
  const uint8_t *cursor;
  const uint8_t *end;

  void skipSpaces() {
    while (cursor < end && (*cursor == ' ' || *cursor == '\t' ||
                            *cursor == '\n' || *cursor == '\r')) ++cursor;
  }

  bool take(char expected) {
    skipSpaces();
    if (cursor == end || *cursor != expected) return false;
    ++cursor;
    return true;
  }

  bool readString(JsonText &text) {
    if (!take('"')) return false;  // Les nombres et les booleens ne sont pas des chaines.
    text.start = cursor;
    while (cursor < end && *cursor != '"') {
      if (*cursor < 0x20 || *cursor == '\\') return false;  // Aucun echappement dans ce format.
      ++cursor;
    }
    if (cursor == end) return false;  // Guillemet fermant manquant.
    text.size = (uint8_t)(cursor - text.start);
    ++cursor;
    return true;
  }
};
}  // namespace detail

// Les ordres MQTT contiennent equipmentId et command, dans les deux ordres.
// Le champ status est reserve au retour d'etat de la LED.
inline Value parse(const uint8_t *data, uint8_t length) {
  detail::JsonReader json = {data, data + length};
  if (!json.take('{')) return InvalidCommand;

  bool hasId = false;
  bool idMatches = false;
  Value command = InvalidCommand;
  for (uint8_t field = 0; field < 2; ++field) {
    if (field && !json.take(',')) return InvalidCommand;
    detail::JsonText key, value;
    if (!json.readString(key) || !json.take(':') || !json.readString(value)) return InvalidCommand;

    if (key.equals("equipmentId") && !hasId) {
      hasId = true;
      idMatches = value.equals(EQUIPMENT_ID);  // Comparaison exacte, sans conversion numerique.
    } else if (key.equals("command") && command == InvalidCommand) {
      if (value.equals("ON")) command = LedOn;
      else if (value.equals("OFF")) command = LedOff;
      else return InvalidCommand;
    } else {
      return InvalidCommand;  // Cle inconnue ou presente deux fois.
    }
  }
  if (!json.take('}')) return InvalidCommand;
  json.skipSpaces();
  if (json.cursor != json.end || !hasId || command == InvalidCommand) return InvalidCommand;
  return idMatches ? command : OtherEquipment;
}

inline bool isForThisCard(Value command) {
  return command == LedOn || command == LedOff;
}
}  // namespace EquipmentCommand

#endif
