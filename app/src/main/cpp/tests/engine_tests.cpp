#include "engine/CommandLog.hpp"
#include "engine/OneEuroFilter.hpp"
#include "engine/TileStore.hpp"

#include <cassert>
#include <cmath>
#include <iostream>

int main() {
    // 1. Test OneEuroFilter : lissage du bruit à basse vitesse + préservation des sommets
    {
        esquisse::OneEuroFilter filter(1.2f, 0.015f);
        auto [x0, y0] = filter.filter(100.0f, 100.0f, 0.0);
        assert(x0 == 100.0f && y0 == 100.0f);

        auto [x1, y1] = filter.filter(102.0f, 100.0f, 16.0);
        assert(x1 > 100.0f && x1 < 102.0f); // lissé à faible vitesse

        // Virage brusque > 90 deg à vitesse normale -> doit préserver le sommet
        filter.filter(120.0f, 100.0f, 32.0);
        filter.filter(140.0f, 100.0f, 48.0);
        auto [xc, yc] = filter.filter(105.0f, 130.0f, 64.0);
        assert(std::abs(xc - 105.0f) < 1e-3f && std::abs(yc - 130.0f) < 1e-3f);
    }

    // 2. Test TileStore : allocation paresseuse, cancelStroke, Undo/Redo
    {
        esquisse::TileStore store(1920, 1200);
        assert(store.allocatedTileCount() == 0);

        store.beginStroke();
        store.stampDab(100.0f, 100.0f, 10.0f, 0xFF0000FFu, 1.0f, 0.7f, 0.6f, false);
        assert(store.allocatedTileCount() == 1);
        store.cancelStroke();
        assert(store.allocatedTileCount() == 0);
        assert(!store.canUndo());

        store.beginStroke();
        store.stampDab(100.0f, 100.0f, 10.0f, 0xFF0000FFu, 1.0f, 0.7f, 0.6f, false);
        store.commitStroke();
        assert(store.allocatedTileCount() == 1);
        assert(store.canUndo());

        assert(store.undo());
        assert(store.allocatedTileCount() == 0);
        assert(store.canRedo());

        assert(store.redo());
        assert(store.allocatedTileCount() == 1);
    }

    // 3. Test CommandLog
    {
        esquisse::CommandLog log;
        log.beginStroke(0xFF112233u, 6.0f, 0.8f, false);
        log.appendPoint(10.0f, 20.0f, 0.9f);
        log.commitStroke();
        assert(log.activeCount() == 1);
        log.stepBack();
        assert(log.activeCount() == 0);
        log.stepForward();
        assert(log.activeCount() == 1);
    }

    std::cout << "All C++20 engine tests passed.\n";
    return 0;
}
