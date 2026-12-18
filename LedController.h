#ifndef LED_CONTROLLER_H  // Evite plusieurs inclusions de cet en-tete.
#define LED_CONTROLLER_H

#include <Arduino.h>  // Fournit les types et les fonctions Arduino.

// Commande la LED integree de la carte ou une autre broche choisie.
class LedController {
public:
  explicit LedController(uint8_t pin);  // Memorise la broche de sortie.
  void begin();  // Initialise la sortie et eteint la LED.
  void set(bool on);  // Allume ou eteint la LED.

private:
  uint8_t pin_;  // Broche reliee a la LED.
};

#endif  // Termine la protection contre les inclusions multiples.
