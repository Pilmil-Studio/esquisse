#pragma once
// Catalogue commun des scènes de parité. Chaque scène est jouée une fois sur le rendu CPU (référence) puis sur un
// rendu GPU (GLES : engine/render_gles/tests, Metal : engine/render_metal/tests) ; les captures sont comparées pixel à
// pixel, sur les quatre canaux. Aucune dépendance à gtest, XCTest, GL ou Metal.
//
// Seuil : écart maximal par canal, 0 sauf justification écrite avec la scène (Seuil::motif). Un seul pixel au-delà fait
// échouer la capture.
//
// Divergence connue (Seuil::connue) : écart réel entre rendus, analysé et pas encore corrigé. Le seuil strict ne change
// pas ; l'écart est annoncé à chaque passage avec sa cause. Il n'est admis que sur les rendus où il a été mesuré, borné
// en hauteur et en étendue (Borne).
//
// Effets (Scene::effets) : paires « capture, la même sans l'effet testé ». engine_tests vérifie qu'un rendu qui rendrait
// la seconde à la place de la première serait rejeté : une capture identique avec et sans l'effet ne prouve rien.
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/RenderBackend.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse::parity {

// Surface d'un rendu : ce que le catalogue ne peut pas faire à travers RenderBackend.
class Target {
public:
    virtual ~Target() = default;
    virtual RenderBackend& backend() = 0;
    virtual bool reference() const { return false; }
    // Après backend().init : surface d'affichage à la taille de la toile.
    virtual bool setSurface(int w, int h) = 0;
    // Avant present() ou es_render_full.
    virtual void bindSurface() {}
    // RGBA8, haut en premier.
    virtual std::vector<std::uint8_t> readSurface() = 0;
};

class CpuTarget final : public Target {
public:
    RenderBackend& backend() override { return cpu_; }
    bool reference() const override { return true; }
    bool setSurface(int w, int h) override {
        cpu_.setScreenSize(w, h);
        return true;
    }
    std::vector<std::uint8_t> readSurface() override { return cpu_.screen(); }

private:
    CpuRenderBackend cpu_;
};

enum class Rendu { Gles, Metal };

// Bornes d'une divergence connue sur un rendu : écart maximal et nombre de pixels au-delà du seuil. 0 = non concerné.
struct Borne {
    int ecart = 0;
    int pixels = 0;
};

struct Seuil {
    int max = 0;
    const char* motif = "";
    const char* connue = nullptr;
    Borne gles{};
    Borne metal{};
};

struct Capture {
    std::string label;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
    Seuil seuil;
};

struct Run {
    std::vector<Capture> captures;
    std::vector<std::string> errors;   // préparation de la scène qui échoue (API moteur, relecture...)
};

struct Scene {
    const char* name;
    void (*play)(Target&, Run&);
    Seuil seuil;                                                  // de toutes les captures de la scène...
    std::vector<std::pair<const char*, Seuil>> exceptions{};      // ...sauf celles nommées ici
    std::vector<std::pair<std::string, std::string>> effets{};    // {capture, la même sans l'effet}
};

const std::vector<Scene>& catalogue();

Run playScene(const Scene& scene, Target& target);

struct Difference {
    bool ok = false;
    int maxDiff = 0;
    int pixelsOver = 0;
    std::string report;   // toujours rempli : une ligne « PARITE ... » avec l'écart mesuré
};

Difference compare(const std::string& scene, const Capture& reference, const Capture& actual, Rendu rendu);

} // namespace esquisse::parity
