// Codice QR per l'indirizzo della condivisione ai telefoni (sul Mac lo fa CIQRCodeGenerator). Scritto qui, senza
// librerie: versione 3 (29×29 moduli), correzione M, testo in modalità byte, fino a 42 caratteri ("http://IP:porta").
#pragma once
#include <string>
#include <vector>

/// Moduli riga per riga (true = nero), lato × lato; vuoto se il testo è troppo lungo.
std::vector<bool> codiceQR(const std::string &testo, int &lato);
