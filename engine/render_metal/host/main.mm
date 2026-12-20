// Hôte iOS de la toile Metal. Compilé avec ARC.
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CADisplayLink.h>
#import <TargetConditionals.h>
#import <UIKit/UIKit.h>

#include <algorithm>
#include <array>
#include <cstdint>

#include "PencilInput.hpp"
#include "esquisse_engine.h"
#include "esquisse_metal.h"

@interface MetalCanvasView : UIView <UIPencilInteractionDelegate>
@end

@implementation MetalCanvasView {
    es_engine* _engine;
    void* _backend;
    CADisplayLink* _displayLink;
    UITouch* _activeTouch;
    double _lastSampleTime;
    std::array<es_raw_sample, 16> _predicted;
    int _predictionCount;
    int _brush;
    std::uint64_t _seed;
    bool _backgrounded;
    bool _cancelPending;
    bool _needsFullRender;
}

static const int kCanvasSide = 2048;

+ (Class)layerClass {
    return [CAMetalLayer class];
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self == nil) {
        return nil;
    }
    _backend = es_metal_backend_create((__bridge void*)self.layer);
    if (_backend == nullptr) {
        return self;
    }
    es_config config = {};
    config.budget_bytes = 96u * 1024u * 1024u;
    config.canvas_w = kCanvasSide;
    config.canvas_h = kCanvasSide;
    config.dp_per_px = static_cast<float>(UIScreen.mainScreen.scale);
    _engine = es_engine_create(&config, _backend);

    NSString* documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    NSString* sheet = [documents stringByAppendingPathComponent:@"feuillet"];
    [NSFileManager.defaultManager createDirectoryAtPath:sheet withIntermediateDirectories:YES attributes:nil error:nil];
    if (_engine != nullptr && (es_doc_open(_engine, sheet.fileSystemRepresentation) != ES_OK ||
                               es_gl_init(_engine) != ES_OK)) {
        es_engine_destroy(_engine);
        _engine = nullptr;
    }

    self.multipleTouchEnabled = YES;
    _brush = ES_BRUSH_PENCIL;
    _seed = (static_cast<std::uint64_t>(arc4random()) << 32u) | arc4random();
    UIPencilInteraction* interaction = [[UIPencilInteraction alloc] init];
    interaction.delegate = self;
    [self addInteraction:interaction];

    NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
    [center addObserver:self
               selector:@selector(memoryWarning:)
                   name:UIApplicationDidReceiveMemoryWarningNotification
                 object:nil];
    [center addObserver:self
               selector:@selector(enteredBackground:)
                   name:UIApplicationWillResignActiveNotification
                 object:nil];
    [center addObserver:self
               selector:@selector(becameActive:)
                   name:UIApplicationDidBecomeActiveNotification
                 object:nil];
    return self;
}

- (void)dealloc {
    [_displayLink invalidate];
    [NSNotificationCenter.defaultCenter removeObserver:self];
    if (_engine != nullptr) {
        es_doc_close(_engine);
        es_engine_destroy(_engine);
    }
    if (_backend != nullptr) {
        es_metal_backend_destroy(_backend);
    }
}

- (void)didMoveToWindow {
    [super didMoveToWindow];
    [_displayLink invalidate];
    _displayLink = nil;
    UIWindow* window = self.window;
    if (window == nil) {
        [self cancelStroke];
        return;
    }
    _displayLink = [window.screen displayLinkWithTarget:self selector:@selector(displayFrame:)];
    const float maxRate = std::min(120.0f, static_cast<float>(window.screen.maximumFramesPerSecond));
    _displayLink.preferredFrameRateRange = CAFrameRateRangeMake(std::min(60.0f, maxRate), maxRate, maxRate);
    [_displayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    _displayLink.paused = _backgrounded;
}

- (void)layoutSubviews {
    [super layoutSubviews];
    UIScreen* screen = self.window.screen ?: UIScreen.mainScreen;
    const CGFloat scale = screen.scale;
    self.contentScaleFactor = scale;
    CAMetalLayer* layer = static_cast<CAMetalLayer*>(self.layer);
    const CGSize size = CGSizeMake(self.bounds.size.width * scale, self.bounds.size.height * scale);
    if (!CGSizeEqualToSize(layer.drawableSize, size)) {
        [self cancelStroke];
        layer.drawableSize = size;
    }
    [self requestFrame];
}

- (bool)canvasToScreen:(float*)matrix {
    const CGSize size = static_cast<CAMetalLayer*>(self.layer).drawableSize;
    if (size.width <= 0 || size.height <= 0) return false;
    const float width = static_cast<float>(size.width);
    const float height = static_cast<float>(size.height);
    const float zoom = 0.95f * std::min(width, height) / static_cast<float>(kCanvasSide);
    const float side = zoom * static_cast<float>(kCanvasSide);
    const std::array<float, 9> view{
        zoom, 0.0f, (width - side) * 0.5f, 0.0f, zoom, (height - side) * 0.5f, 0.0f, 0.0f, 1.0f
    };
    std::copy(view.begin(), view.end(), matrix);
    return true;
}

- (void)requestFrame {
    if (!_backgrounded) _displayLink.paused = NO;
}

- (void)displayFrame:(CADisplayLink*)link {
    link.paused = YES;
    float view[9];
    if (_engine == nullptr || _backgrounded || ![self canvasToScreen:view]) return;
    if (_activeTouch != nil && !_needsFullRender) {
        es_render_front(_engine, view, _predicted.data(), _predictionCount);
    } else {
        es_render_full(_engine, view);
        _needsFullRender = false;
    }
}

- (bool)retryPendingCancel {
    if (!_cancelPending) return true;
    if (_engine != nullptr && es_stroke_cancel(_engine) != ES_OK) return false;
    _cancelPending = false;
    return true;
}

- (es_raw_sample)sampleForTouch:(UITouch*)touch {
    const CGPoint position = [touch preciseLocationInView:self];
    const bool pencil = touch.type == UITouchTypePencil;
    return esquisse::pencil::sample(position.x, position.y, self.contentScaleFactor, touch.timestamp,
                                    touch.force, touch.maximumPossibleForce, touch.altitudeAngle,
                                    pencil ? [touch azimuthAngleInView:self] : 0.0, pencil);
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (_engine == nullptr || _activeTouch != nil || _backgrounded || ![self retryPendingCancel]) return;
    for (UITouch* touch in touches) {
#if TARGET_OS_SIMULATOR
        if (touch.type != UITouchTypePencil && touch.type != UITouchTypeDirect) continue;
#else
        if (touch.type != UITouchTypePencil) continue;
#endif
        float view[9];
        if (![self canvasToScreen:view]) return;
        const float k = 1.0f / view[0];
        const float inverse[9] = {k, 0, -view[2] * k, 0, k, -view[5] * k, 0, 0, 1};
        const es_raw_sample first = [self sampleForTouch:touch];
        if (es_stroke_begin(_engine, _brush, _brush == ES_BRUSH_ERASER ? 24.0f : 5.0f,
                            0xFF252321u, 1.0f, ++_seed, inverse, &first) == ES_OK) {
            _activeTouch = touch;
            _lastSampleTime = first.t_ms;
            [self updatePredictions:event];
            [self requestFrame];
        }
        return;
    }
}

- (bool)addTouchesFromEvent:(UIEvent*)event {
    NSArray<UITouch*>* touches = [event coalescedTouchesForTouch:_activeTouch] ?: @[_activeTouch];
    std::array<es_raw_sample, 32> samples;
    int count = 0;
    for (UITouch* touch in touches) {
        const es_raw_sample sample = [self sampleForTouch:touch];
        if (sample.t_ms <= _lastSampleTime) continue;
        _lastSampleTime = sample.t_ms;
        samples[count++] = sample;
        if (count == static_cast<int>(samples.size())) {
            if (es_stroke_add(_engine, samples.data(), count) != ES_OK) return false;
            count = 0;
        }
    }
    return count == 0 || es_stroke_add(_engine, samples.data(), count) == ES_OK;
}

- (void)updatePredictions:(UIEvent*)event {
    _predictionCount = 0;
    double lastTime = _lastSampleTime;
    for (UITouch* touch in [event predictedTouchesForTouch:_activeTouch]) {
        const es_raw_sample sample = [self sampleForTouch:touch];
        if (sample.t_ms <= lastTime) continue;
        _predicted[_predictionCount++] = sample;
        lastTime = sample.t_ms;
        if (_predictionCount == static_cast<int>(_predicted.size())) break;
    }
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (_activeTouch == nil || ![touches containsObject:_activeTouch]) return;
    if (![self addTouchesFromEvent:event]) {
        [self cancelStroke];
        return;
    }
    [self updatePredictions:event];
    [self requestFrame];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (_activeTouch == nil || ![touches containsObject:_activeTouch]) return;
    if (![self addTouchesFromEvent:event]) {
        [self cancelStroke];
        return;
    }
    if (es_stroke_end(_engine) != ES_OK) {
        [self cancelStroke];
        return;
    }
    _activeTouch = nil;
    _predictionCount = 0;
    _needsFullRender = true;
    [self requestFrame];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (_activeTouch != nil && [touches containsObject:_activeTouch]) [self cancelStroke];
}

- (void)cancelStroke {
    if (_activeTouch == nil) return;
    // Si l'annulation échoue, le moteur garde son trait actif : on la retente avant le prochain trait.
    if (es_stroke_cancel(_engine) != ES_OK) _cancelPending = true;
    _activeTouch = nil;
    _predictionCount = 0;
    _needsFullRender = true;
    [self requestFrame];
}

- (void)pencilInteractionDidTap:(UIPencilInteraction*)interaction {
    const UIPencilPreferredAction action = UIPencilInteraction.preferredTapAction;
    if (action == UIPencilPreferredActionSwitchEraser || action == UIPencilPreferredActionSwitchPrevious) {
        _brush = _brush == ES_BRUSH_ERASER ? ES_BRUSH_PENCIL : ES_BRUSH_ERASER;
    }
}

- (void)memoryWarning:(NSNotification*)note {
    if (_engine != nullptr) {
        es_trim(_engine, 2);
    }
    es_metal_backend_release_memory(_backend);
    [self requestFrame];
}

- (void)enteredBackground:(NSNotification*)note {
    _backgrounded = true;
    _displayLink.paused = YES;
    [self cancelStroke];
    if (_engine != nullptr) {
        es_doc_checkpoint(_engine);
    }
}

- (void)becameActive:(NSNotification*)note {
    _backgrounded = false;
    [self requestFrame];
}

@end

@interface EsquisseAppDelegate : UIResponder <UIApplicationDelegate>
@property(nonatomic, strong) UIWindow* window;
@end

@implementation EsquisseAppDelegate

- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)launchOptions {
    UIViewController* controller = [[UIViewController alloc] init];
    controller.view = [[MetalCanvasView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = controller;
    [self.window makeKeyAndVisible];
    return YES;
}

@end

int main(int argc, char* argv[]) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([EsquisseAppDelegate class]));
    }
}
