#pragma once

#include <cstdint>
#include <string>

#include "doc/doc_state.hpp"

namespace esquisse {

// Appeler sur le fil propriétaire du moteur, journal stable, hors trait et après rejeu.
// expectedLastSeq = nextSeq_ - 1, y compris les enregistrements sans effet sur les pixels.
// En cas de succès, out reçoit les chemins éditables avec leurs identifiants. Tout refus laisse out intact.
// Avant l'insertion, l'appelant vérifie les pixels source à jour (comparaison des pixels rendus avec tolérance ;
// Engine::pathsCoverLayerPixels ne contrôle que le recouvrement approché).
int reconstructJournalVectorLayer(const std::string& docDir,
                                  std::uint64_t expectedLastSeq,
                                  const LayerState& source,
                                  VectorLayerData& out);

} // namespace esquisse
