#import <XCTest/XCTest.h>

#include "../host/PencilInput.hpp"

@interface PencilInputTests : XCTestCase
@end

@implementation PencilInputTests

- (void)testPencilSampleUsesDrawablePixelsAndEngineAngles {
    const auto sample = esquisse::pencil::sample(20, 10, 2, 1.25, 2, 4, 0.7853981634, 1.2, true);
    XCTAssertEqual(sample.sx, 40.f);
    XCTAssertEqual(sample.sy, 20.f);
    XCTAssertEqual(sample.t_ms, 1250.0);
    XCTAssertEqual(sample.pressure, 0.5f);
    XCTAssertEqualWithAccuracy(sample.tilt, 0.7853981634f, 0.00001f);
    XCTAssertEqualWithAccuracy(sample.orientation, 1.2f, 0.00001f);
}

- (void)testPencilPressureIsClampedAndUnavailableForceUsesTheFallback {
    const auto aboveMax = esquisse::pencil::sample(0, 0, 1, 0, 5, 4, 2, 0, true);
    XCTAssertEqual(aboveMax.pressure, 1.f);
    XCTAssertEqual(aboveMax.tilt, 0.f);
    const auto unknown = esquisse::pencil::sample(0, 0, 1, 0, 0, 0, 1, 0, true);
    XCTAssertEqual(unknown.pressure, -1.f);
    const auto touch = esquisse::pencil::sample(0, 0, 1, 0, 2, 4, 1, 1, false);
    XCTAssertEqual(touch.pressure, -1.f);
    XCTAssertEqual(touch.tilt, 0.f);
    XCTAssertEqual(touch.orientation, 0.f);
}

@end
