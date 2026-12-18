#ifndef ON_OFF_LED_SMS_TEXT_H
#define ON_OFF_LED_SMS_TEXT_H

#include <stdint.h>
#include <string.h>

// Le SIM900 transmet le corps d'un SMS en texte ou en chiffres hexadecimaux.
namespace SmsText {
enum Command : uint8_t { Invalid, LedOn, LedOff };

inline int8_t digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// Les appelants verifient le nombre de caracteres avant de lire une paire.
inline int16_t hexByte(const char *p) {
  const int8_t hi = digit(p[0]), lo = digit(p[1]);
  if (hi < 0 || lo < 0) return -1;
  return (hi << 4) | lo;
}

// Le telephone envoie un mot en clair. Le SIM900 peut le transmettre en HEX.
// Lecture directe, sans copie du SMS et sans accepter un simple prefixe ON ou OFF.
inline Command parse(const char *raw, bool hexMode) {
  const size_t size = strlen(raw);
  if (!size || size > 320) return Invalid;
  const bool hex = hexMode && size >= 2 && hexByte(raw) >= 0;
  if ((!hex && size > 160) || (hex && size % 2)) return Invalid;

  // UCS2 big-endian, avec ou sans marque d'ordre des octets.
  const bool bom = hex && size >= 4 && hexByte(raw) == 0xFE && hexByte(raw + 2) == 0xFF;
  const bool ucs2 = hex && (bom || hexByte(raw) == 0);
  if (ucs2 && (size % 4 || size > 280)) return Invalid;
  const uint8_t step = ucs2 ? 4 : (hex ? 2 : 1);
  char word[4] = {};
  uint8_t used = 0;
  bool trailingSpace = false;
  for (size_t i = bom ? 4 : 0; i < size; i += step) {
    if (ucs2 && hexByte(raw + i) != 0) return Invalid;
    const int16_t c = hex ? hexByte(raw + i + (ucs2 ? 2 : 0)) : (uint8_t)raw[i];
    if (c == ' ' || c == '\t') {
      if (used) trailingSpace = true;
      continue;
    }
    if (trailingSpace || used >= 3 || (c != 'O' && c != 'N' && c != 'F')) return Invalid;
    word[used++] = (char)c;
  }
  if (!strcmp(word, "ON")) return LedOn;
  if (!strcmp(word, "OFF")) return LedOff;
  return Invalid;
}
}  // namespace SmsText

#endif
