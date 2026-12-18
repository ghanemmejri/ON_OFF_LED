#include "LedController.h"  // Charge la declaration de la classe.

LedController::LedController(uint8_t pin) : pin_(pin) {}  // Enregistre la broche.

void LedController::begin() {
  digitalWrite(pin_, LOW);  // Prepare un niveau bas avant d'activer la sortie.
  pinMode(pin_, OUTPUT);  // Configure la broche comme sortie.
}

void LedController::set(bool on) {
  digitalWrite(pin_, on ? HIGH : LOW);  // Met la LED dans l'etat demande.
}
