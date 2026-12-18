#ifndef LED_SMS_CONTROLLER_H // Evite les inclusions multiples de ce fichier.
#define LED_SMS_CONTROLLER_H // Definit le symbole de protection du fichier.

#include <Arduino.h> // Importe les fonctions et types Arduino.
#include <SoftwareSerial.h> // Importe la liaison serie logicielle.
#include "Config.h" // Importe les parametres du projet.
#include "LedController.h" // Importe le controleur de la LED.

#if COMMUNICATION_MODE == MODE_SMS // Compile ce module uniquement lorsque le mode SMS est choisi.
// Reception directe des SMS +CMT sur Arduino Uno ; les SMS peuvent etre retardes ou perdus.
// Le numero de telephone seul ne constitue pas une authentification forte.
class SmsController { // Declare la classe responsable des SMS.
public: // Expose les fonctions utilisables depuis les autres modules.
  SmsController(SoftwareSerial &modem, LedController &led); // Declare le constructeur avec modem et LED.
  void begin(); // Declare l initialisation du controleur.
  void loop(); // Declare le traitement periodique du controleur.

private: // Reserve les elements suivants a cette classe.
  enum State : uint8_t { RetryWait, WaitAt, WaitEcho, WaitPin, // Declare les etats possibles de la machine SMS.
                         WaitRegistration, WaitText, WaitCharset, WaitIra, WaitCnmi, Ready, WaitHealth };
  SoftwareSerial &modem_; // Conserve la reference vers le port serie du modem.
  LedController &led_; // Conserve la reference vers le controleur de la LED.
  State state_; // Memorise l etat courant de la machine.
  unsigned long stateAt_; // Memorise le debut de l etat courant.
  unsigned long healthAt_; // Memorise le dernier controle du modem.
  unsigned long bodyAt_; // Memorise le debut de l attente du corps du SMS.
  unsigned long lineAt_; // Memorise l instant du dernier caractere recu.
  bool simReady_; // Indique si la carte SIM est prete.
  bool registered_; // Indique si le modem est enregistre sur le reseau.
  bool bodyPending_; // Indique si le corps d un SMS est attendu.
  bool authorized_; // Indique si le numero expediteur est autorise.
  bool hexMode_ = false; // Seul le mode HEX peut aussi presenter le numero en hexadecimal.
  bool overflow_; // Indique si la ligne recue depasse le tampon.
  char line_[322]; // 160 codes GSM en HEX, un retour chariot et la fin de chaine.
  uint16_t length_; // Les SMS en HEX peuvent depasser 255 caracteres.

  void startCommand(const __FlashStringHelper *command, State state); // Declare l envoi d une commande AT et le changement d etat.
  void retry(const __FlashStringHelper *reason); // Declare la mise en attente avant une nouvelle initialisation.
  void handleLine(char *line); // Declare le traitement d une ligne provenant du modem.
  void handleSms(const char *message); // Accepte ON ou OFF du numero autorise.
  void processByte(char byteValue); // Declare le traitement d un caractere recu.
  bool validSender(const char *header) const; // Declare la verification du numero expediteur.
  bool registrationOk(const char *line) const; // Declare la verification de l enregistrement reseau.
}; // Ferme le bloc ou la declaration en cours.
#endif // Termine la condition de compilation en cours.

#endif // Termine la condition de compilation en cours.
