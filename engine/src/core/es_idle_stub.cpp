// Bouchon provisoire de es_idle (contrat v2.1) : remplacé par la tâche P1 (travail de fond par tranches).
#include "esquisse_engine.h"

extern "C" int es_idle(es_engine* e, int budget_us) {
    (void)e;
    (void)budget_us;
    return 0;
}
