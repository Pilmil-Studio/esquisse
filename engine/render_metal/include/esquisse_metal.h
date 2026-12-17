/* Façade C du rendu Metal, pour les hôtes qui ne parlent pas C++ (Swift, cinterop Kotlin).
 * Le pointeur renvoyé est un esquisse::RenderBackend* : il se passe tel quel à es_engine_create().
 * L'appelant le détruit après es_engine_destroy(). Un seul thread. */
#ifndef ESQUISSE_METAL_H
#define ESQUISSE_METAL_H

#ifdef __cplusplus
extern "C" {
#endif

void* es_metal_backend_create(void* ca_metal_layer); /* CAMetalLayer*, NULL possible ; NULL en retour sans GPU */
void es_metal_backend_destroy(void* backend);
void es_metal_backend_release_memory(void* backend); /* à l'avertissement mémoire, avec es_trim */

#ifdef __cplusplus
}
#endif

#endif
