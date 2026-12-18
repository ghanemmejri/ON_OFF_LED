#include "SmsController.h" // Importe la declaration du controleur SMS.

#if COMMUNICATION_MODE == MODE_SMS // Compile ce module uniquement lorsque le mode SMS est choisi.
#include "SmsText.h" // Lit ON ou OFF sans JSON ni identifiant d'equipement.
#include <string.h> // Importe les fonctions de manipulation des chaines.
#include <stdlib.h> // Importe notamment la conversion de texte en nombre.

namespace { // Limite la visibilite des outils suivants a ce fichier.
const unsigned long COMMAND_TIMEOUT_MS = 10000UL; // Fixe le delai maximal de reponse a une commande AT.
const unsigned long RETRY_DELAY_MS = 15000UL; // Fixe le delai avant une nouvelle initialisation.
const unsigned long BODY_TIMEOUT_MS = 15000UL; // Fixe le delai maximal d attente du texte du SMS.
const unsigned long PARTIAL_LINE_TIMEOUT_MS = 3000UL; // Fixe le delai maximal d attente d une ligne complete.
const unsigned long HEALTH_PERIOD_MS = 120000UL; // Fixe l intervalle entre les controles du modem.

void trimAscii(char *text) { // Definit le retrait des espaces en debut et fin de texte.
  char *first = text; // Pointe au debut du texte a nettoyer.
  while (*first == ' ' || *first == '\t' || *first == '\r') ++first; // Ignore les espaces initiaux reconnus.
  if (first != text) memmove(text, first, strlen(first) + 1); // Replace le texte sans espaces initiaux au debut du tampon.
  size_t len = strlen(text); // Calcule la longueur restante du texte.
  while (len && (text[len - 1] == ' ' || text[len - 1] == '\t' || text[len - 1] == '\r')) text[--len] = '\0'; // Supprime les espaces de fin et termine la chaine.
} // Ferme le bloc ou la declaration en cours.
} // Ferme le bloc ou la declaration en cours.

SmsController::SmsController(SoftwareSerial &modem, LedController &led) // Definit le constructeur du controleur SMS.
    : modem_(modem), led_(led), state_(RetryWait), stateAt_(0), // Initialise les references, l etat et son horodatage.
      healthAt_(0), bodyAt_(0), lineAt_(0), simReady_(false), // Initialise les horodatages et l etat de la SIM.
      registered_(false), bodyPending_(false), authorized_(false), // Initialise les indicateurs de reseau et de SMS.
      overflow_(false), length_(0) { // Initialise le tampon de lecture sans debordement.
  line_[0] = '\0'; // Initialise une ligne vide.
} // Ferme le bloc ou la declaration en cours.

void SmsController::begin() { // Prepare le controleur pour la reception SMS.
  modem_.listen(); // Donne l ecoute SoftwareSerial au modem SIM900.
  state_ = RetryWait; // Place la machine en attente avant initialisation.
  stateAt_ = millis() - RETRY_DELAY_MS + 3000UL; // Planifie le premier essai apres environ trois secondes.
  healthAt_ = millis(); // Memorise le moment du dernier controle.
  length_ = 0; // Vide la longueur de la ligne en cours.
  overflow_ = false; // Efface l indicateur de debordement.
  bodyPending_ = false; // Annule l attente du corps de SMS.
  authorized_ = false;
  hexMode_ = false;
  Serial.println(F("Mode SMS ON/OFF : initialisation du SIM900"));
} // Ferme le bloc ou la declaration en cours.

void SmsController::startCommand(const __FlashStringHelper *command, State state) { // Envoie une commande AT et enregistre le nouvel etat.
  state_ = state; // Enregistre l etat de reponse attendu.
  stateAt_ = millis(); // Demarre le chronometrage de cet etat.
  Serial.print(F("AT> ")); // Affiche le diagnostic correspondant sur le moniteur serie.
  Serial.println(command); // Affiche le diagnostic correspondant sur le moniteur serie.
  modem_.println(command); // Transmet la commande au modem avec fin de ligne.
} // Ferme le bloc ou la declaration en cours.

void SmsController::retry(const __FlashStringHelper *reason) { // Signale l erreur et programme une nouvelle tentative.
  Serial.print(F("SMS indisponible : ")); // Affiche le diagnostic correspondant sur le moniteur serie.
  Serial.println(reason); // Affiche le diagnostic correspondant sur le moniteur serie.
  Serial.println(F("Nouvel essai d'initialisation dans 15 secondes")); // Affiche le diagnostic correspondant sur le moniteur serie.
  state_ = RetryWait; // Place la machine en attente avant initialisation.
  stateAt_ = millis(); // Demarre le chronometrage de cet etat.
  bodyPending_ = false; // Annule l attente du corps de SMS.
  authorized_ = false; // Efface l autorisation de l expediteur precedent.
  length_ = 0; // Vide la longueur de la ligne en cours.
  overflow_ = false; // Efface l indicateur de debordement.
} // Ferme le bloc ou la declaration en cours.

bool SmsController::validSender(const char *header) const { // Verifie le numero dans un en-tete de reception SMS.
  const char *first = header + 5; // L'appelant a deja reconnu le prefixe +CMT:.
  while (*first == ' ' || *first == '\t') ++first;
  if (*first != '"') return false; // Seul le premier champ peut contenir l'expediteur.
  const char *last = strchr(first + 1, '"'); // Recherche le guillemet fermant du numero expediteur.
  if (!last || last == first + 1 || last[1] != ',') return false; // Refuse un champ vide ou mal ferme.
  const size_t size = last - first - 1;
  const size_t expected = strlen(AUTHORIZED_NUMBER);
  if (size == expected) return memcmp(first + 1, AUTHORIZED_NUMBER, size) == 0;
  // Selon le firmware, le numero international peut aussi arriver sous la forme 2B3231...
  if (!hexMode_ || size != 2 * expected || AUTHORIZED_NUMBER[0] != '+') return false;
  for (size_t i = 0; i < expected; ++i) {
    if (SmsText::hexByte(first + 1 + 2 * i) != AUTHORIZED_NUMBER[i]) return false;
  }
  return true;
} // Ferme le bloc ou la declaration en cours.

bool SmsController::registrationOk(const char *line) const { // Analyse le statut de l enregistrement sur le reseau.
  const char *value = strchr(line, ':'); // Recherche le separateur avant les valeurs de reponse.
  if (!value) return false; // Refuse une reponse depourvue de separateur.
  value++; // Avance au debut des valeurs.
  char *end; // Declare le pointeur de fin de conversion.
  long first = strtol(value, &end, 10); // Convertit le premier nombre recu.
  if (end == value) return false; // Refuse la reponse si aucun nombre n est lu.
  while (*end == ' ') end++; // Ignore les espaces apres le nombre.
  if (*end == ',') { // Detecte le format avec deux nombres separes par une virgule.
    value = end + 1; // Pointe sur le second nombre.
    first = strtol(value, &end, 10); // Convertit le statut reseau apres la virgule.
    if (end == value) return false; // Refuse la reponse si aucun nombre n est lu.
  } // Ferme le bloc ou la declaration en cours.
  return first == 1 || first == 5; // Accepte le reseau nominal ou l itinerance.
} // Ferme le bloc ou la declaration en cours.

void SmsController::handleSms(const char *message) { // Traite le texte du SMS recu.
  if (!authorized_) { // Ignore les SMS venant d un numero non autorise.
    Serial.println(F("SMS ignore : numero non autorise ou illisible")); // Affiche le diagnostic correspondant sur le moniteur serie.
    return; // Termine immediatement cette fonction.
  } // Ferme le bloc ou la declaration en cours.
  if (state_ != Ready && state_ != WaitHealth) { // Ignore les SMS pendant l initialisation ou la reconnexion.
    Serial.println(F("SMS ignore pendant initialisation ou reconnexion")); // Affiche le diagnostic correspondant sur le moniteur serie.
    return; // Termine immediatement cette fonction.
  } // Ferme le bloc ou la declaration en cours.
  // Le numero de la SIM designe la carte. Le SMS ne contient que l'ordre.
  const SmsText::Command command = SmsText::parse(message, hexMode_);
  if (command == SmsText::Invalid) {
    Serial.println(F("SMS refuse : envoyer uniquement ON ou OFF"));
    return;
  }
  const bool on = command == SmsText::LedOn;
  led_.set(on); // Seul un SMS valide du bon expediteur peut modifier la LED.
  Serial.println(on ? F("LED = ON") : F("LED = OFF"));
} // Ferme le bloc ou la declaration en cours.

void SmsController::handleLine(char *line) { // Analyse une ligne complete recue depuis le modem.
  if (bodyPending_) { // Traite la ligne recue comme corps du SMS attendu.
    bodyPending_ = false; // Annule l attente du corps de SMS.
    // Ne retirer que le CR de la terminaison CRLF. Le decodeur controle le reste du texte.
    const size_t len = strlen(line);
    if (len && line[len - 1] == '\r') line[len - 1] = '\0';
    handleSms(line); // Transmet le texte du SMS au traitement.
    authorized_ = false; // Efface l autorisation de l expediteur precedent.
    return; // Termine immediatement cette fonction.
  } // Ferme le bloc ou la declaration en cours.
  trimAscii(line); // Les reponses AT sont lues independamment du codage des SMS.
  if (!*line) return; // Ignore une ligne vide.
  if (!strncmp(line, "+CMT:", 5)) { // Detecte l en-tete d un nouveau SMS entrant.
    authorized_ = validSender(line); // Verifie le numero de cet expediteur.
    bodyPending_ = true; // Attend le corps du SMS dans la prochaine ligne.
    bodyAt_ = millis(); // Demarre le chronometrage de reception du corps.
    return; // Termine immediatement cette fonction.
  } // Ferme le bloc ou la declaration en cours.
  Serial.print(F("SIM> ")); // Affiche le diagnostic correspondant sur le moniteur serie.
  Serial.println(line); // Affiche le diagnostic correspondant sur le moniteur serie.

  if (!strcmp(line, "NORMAL POWER DOWN") || !strcmp(line, "+CPIN: NOT READY")) { // Detecte un arret du modem ou une SIM indisponible.
    retry(F("modem ou SIM indisponible")); // Programme une nouvelle tentative en indiquant la cause.
    return; // Termine immediatement cette fonction.
  } // Ferme le bloc ou la declaration en cours.
  if (!strncmp(line, "+CREG:", 6)) { // Detecte une reponse concernant l enregistrement reseau.
    registered_ = registrationOk(line); // Met a jour l etat d enregistrement reseau.
    if ((state_ == Ready || state_ == WaitHealth) && !registered_) { // Detecte une perte de reseau lorsque le service fonctionne.
      retry(F("reseau non enregistre")); // Programme une nouvelle tentative en indiquant la cause.
      return; // Termine immediatement cette fonction.
    } // Ferme le bloc ou la declaration en cours.
  } // Ferme le bloc ou la declaration en cours.
  if (state_ == WaitPin && !strcmp(line, "+CPIN: READY")) simReady_ = true; // Memorise que la carte SIM a repondu READY.
  if (!strcmp(line, "ERROR") || !strncmp(line, "+CME ERROR:", 11) || !strncmp(line, "+CMS ERROR:", 11)) { // Detecte les differentes reponses d erreur du modem.
    if (state_ == WaitCharset) {
      startCommand(F("AT+CSCS=\"IRA\""), WaitIra); // Repli si HEX n'est pas disponible.
      return;
    }
    if (state_ != Ready && state_ != RetryWait) retry(F("commande AT refusee")); // Relance l initialisation si une commande attendue echoue.
    return; // Termine immediatement cette fonction.
  } // Ferme le bloc ou la declaration en cours.
  if (strcmp(line, "OK")) return; // Ignore les autres lignes pour les transitions AT.
  switch (state_) { // Choisit la transition selon l etat courant.
    case WaitAt: startCommand(F("ATE0"), WaitEcho); break; // Apres AT, demande la desactivation de l echo.
    case WaitEcho: simReady_ = false; startCommand(F("AT+CPIN?"), WaitPin); break; // Apres ATE0, demande l etat de la SIM.
    case WaitPin: // Traite la fin de la verification de la SIM.
      if (!simReady_) retry(F("carte SIM non prete")); // Relance si la SIM n est pas prete.
      else { registered_ = false; startCommand(F("AT+CREG?"), WaitRegistration); } // Efface l ancien statut et demande l etat reseau.
      break; // Termine cette branche de la machine d etats.
    case WaitRegistration: // Traite la fin de la verification reseau.
      if (!registered_) retry(F("reseau non enregistre")); // Relance si le modem n est pas enregistre.
      else startCommand(F("AT+CMGF=1"), WaitText); // Active le mode texte SMS si le reseau est disponible.
      break; // Termine cette branche de la machine d etats.
    case WaitText:
      hexMode_ = false;
      startCommand(F("AT+CSCS=\"HEX\""), WaitCharset); // La ligne HEX contient le corps complet du SMS.
      break;
    case WaitCharset:
    case WaitIra:
      hexMode_ = state_ == WaitCharset;
      startCommand(F("AT+CNMI=2,2,0,0,0"), WaitCnmi); // Reception directe via +CMT.
      break;
    case WaitCnmi: // Termine la configuration des notifications SMS.
      state_ = Ready; // Indique que le service SMS est pret.
      healthAt_ = millis(); // Memorise le moment du dernier controle.
      Serial.println(F("SMS PRET : envoyer ON ou OFF depuis le numero autorise"));
      break; // Termine cette branche de la machine d etats.
    case WaitHealth: state_ = Ready; healthAt_ = millis(); break; // Revient au service normal apres le controle du modem.
    default: break; // Ne change rien pour les autres etats.
  } // Ferme le bloc ou la declaration en cours.
} // Ferme le bloc ou la declaration en cours.

void SmsController::processByte(char byteValue) { // Ajoute un caractere au traitement des lignes serie.
  lineAt_ = millis(); // Enregistre l instant de reception du caractere.
  if (byteValue == '\0') { overflow_ = true; return; } // Ne jamais accepter un prefixe tronque.
  if (byteValue == '\n') { // Detecte la fin de ligne.
    if (!overflow_) { // Accepte la ligne si elle tient dans le tampon.
      line_[length_] = '\0'; // Termine la chaine de caracteres recue.
      length_ = 0; // Vide la longueur de la ligne en cours.
      handleLine(line_); // Traite la ligne complete.
    } else { // Execute la branche alternative.
      length_ = 0; // Vide la longueur de la ligne en cours.
      overflow_ = false; // Efface l indicateur de debordement.
      bodyPending_ = false; // Annule l attente du corps de SMS.
      authorized_ = false; // Efface l autorisation de l expediteur precedent.
      Serial.println(F("Ligne SIM900 trop longue ou octet nul : ignoree"));
    } // Ferme le bloc ou la declaration en cours.
    return; // Termine immediatement cette fonction.
  } // Ferme le bloc ou la declaration en cours.
  if (length_ < sizeof(line_) - 1) line_[length_++] = byteValue; // Ajoute le caractere si le tampon a encore de la place.
  else overflow_ = true; // Signale une ligne plus longue que le tampon.
} // Ferme le bloc ou la declaration en cours.

void SmsController::loop() { // Execute regulierement la reception et les delais.
  if (modem_.overflow()) { // Detecte la perte de caracteres du tampon serie.
    retry(F("debordement de la liaison serie")); // Programme une nouvelle tentative en indiquant la cause.
    return; // Termine immediatement cette fonction.
  } // Ferme le bloc ou la declaration en cours.
  while (modem_.available()) processByte((char)modem_.read()); // Traite tous les caracteres actuellement disponibles.

  unsigned long now = millis(); // Lit l heure courante pour les temporisations.
  if (bodyPending_ && now - bodyAt_ >= BODY_TIMEOUT_MS) { // Abandonne le corps du SMS si son delai de reception est depasse.
    bodyPending_ = false; // Annule l attente du corps de SMS.
    authorized_ = false; // Efface l autorisation de l expediteur precedent.
    Serial.println(F("SMS incomplet : ignore")); // Affiche le diagnostic correspondant sur le moniteur serie.
  } // Ferme le bloc ou la declaration en cours.
  if ((length_ || overflow_) && now - lineAt_ >= PARTIAL_LINE_TIMEOUT_MS) { // Abandonne une ligne restee incomplete trop longtemps.
    length_ = 0; // Vide la longueur de la ligne en cours.
    overflow_ = false; // Efface l indicateur de debordement.
    bodyPending_ = false; // Annule l attente du corps de SMS.
    authorized_ = false; // Efface l autorisation de l expediteur precedent.
    Serial.println(F("Ligne SIM900 incomplete : ignoree")); // Affiche le diagnostic correspondant sur le moniteur serie.
  } // Ferme le bloc ou la declaration en cours.
  if (state_ == RetryWait && now - stateAt_ >= RETRY_DELAY_MS) { // Demarre une nouvelle initialisation a la fin du delai.
    modem_.listen(); // Donne l ecoute SoftwareSerial au modem SIM900.
    startCommand(F("AT"), WaitAt); // Teste la communication AT avec le modem.
  } else if (state_ == Ready && !bodyPending_ && now - healthAt_ >= HEALTH_PERIOD_MS) { // Lance un controle periodique lorsque le modem est pret.
    startCommand(F("AT"), WaitHealth); // Envoie AT pour verifier la disponibilite du modem.
  } else if (state_ != RetryWait && state_ != Ready && now - stateAt_ >= COMMAND_TIMEOUT_MS) { // Detecte le depassement du delai de reponse AT.
    retry(F("reponse AT absente")); // Programme une nouvelle tentative en indiquant la cause.
  } // Ferme le bloc ou la declaration en cours.
} // Ferme le bloc ou la declaration en cours.
#endif // Termine la condition de compilation en cours.
