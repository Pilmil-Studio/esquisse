// Joue le catalogue commun (engine/tests/parity) sur Metal et le compare au rendu CPU, avec les mêmes seuils que GLES.
// Cible de test EsquisseTests (iosApp/project.yml).
#import <XCTest/XCTest.h>

#include <cstdio>
#include <memory>

#include "../../tests/parity/ParityCatalogue.hpp"
#include "../include/MetalRenderBackend.hpp"

using namespace esquisse;

namespace {

class MetalTarget final : public parity::Target {
public:
    MetalTarget() : metal_(createMetalRenderBackend()) {}
    bool valid() const { return metal_ != nullptr; }
    RenderBackend& backend() override { return *metal_; }
    bool setSurface(int w, int h) override {
        size_ = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
        metal_->setSurfaceSize(w, h);
        return true;
    }
    std::vector<std::uint8_t> readSurface() override {
        std::vector<std::uint8_t> pixels(size_, 0);
        if (!metal_->readSurface(pixels.data())) {
            pixels.clear();   // taille fausse : la comparaison échoue
        }
        return pixels;
    }

private:
    std::unique_ptr<MetalRenderBackend> metal_;
    std::size_t size_ = 0;
};

} // namespace

@interface MetalParityCatalogueTests : XCTestCase
@end

@implementation MetalParityCatalogueTests

- (void)testCatalogueMatchesCpu {
    for (const parity::Scene& scene : parity::catalogue()) {
        parity::CpuTarget reference;
        const parity::Run expected = parity::playScene(scene, reference);
        MetalTarget metal;
        XCTAssertTrue(metal.valid(), @"pas de GPU Metal");
        if (!metal.valid()) {
            return;
        }
        const parity::Run actual = parity::playScene(scene, metal);
        for (const std::string& error : expected.errors) {
            XCTFail(@"%s : CPU, %s", scene.name, error.c_str());
        }
        for (const std::string& error : actual.errors) {
            XCTFail(@"%s : Metal, %s", scene.name, error.c_str());
        }
        XCTAssertEqual(expected.captures.size(), actual.captures.size(), @"%s", scene.name);
        if (expected.captures.size() != actual.captures.size()) {
            continue;
        }
        for (std::size_t i = 0; i < expected.captures.size(); ++i) {
            const parity::Difference d = parity::compare(scene.name, expected.captures[i], actual.captures[i], parity::Rendu::Metal);
            std::printf("%s\n", d.report.c_str());
            XCTAssertTrue(d.ok, @"%@", [NSString stringWithUTF8String:d.report.c_str()]);
        }
    }
}

@end
