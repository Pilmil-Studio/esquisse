// Hôte iOS minimal : affiche la feuille rendue par le moteur sur un CAMetalLayer. Il prouve que
// EsquisseEngine.xcframework se lie et démarre ; la saisie au stylet et l'interface viennent avec la phase 7,
// lots 2 et 3. Compilé avec ARC.
#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>

#include <algorithm>

#include "esquisse_engine.h"
#include "esquisse_metal.h"

@interface EsquisseCanvasView : UIView
@end

@implementation EsquisseCanvasView {
    es_engine* _engine;
    void* _backend;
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
    config.dp_per_px = 1.0f / static_cast<float>(UIScreen.mainScreen.scale);
    _engine = es_engine_create(&config, _backend);

    NSString* documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    NSString* sheet = [documents stringByAppendingPathComponent:@"feuillet"];
    [NSFileManager.defaultManager createDirectoryAtPath:sheet withIntermediateDirectories:YES attributes:nil error:nil];
    if (_engine != nullptr && (es_doc_open(_engine, sheet.fileSystemRepresentation) != ES_OK ||
                               es_gl_init(_engine) != ES_OK)) {
        es_engine_destroy(_engine);
        _engine = nullptr;
    }

    NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
    [center addObserver:self
               selector:@selector(memoryWarning)
                   name:UIApplicationDidReceiveMemoryWarningNotification
                 object:nil];
    [center addObserver:self
               selector:@selector(enteredBackground)
                   name:UIApplicationDidEnterBackgroundNotification
                 object:nil];
    return self;
}

- (void)dealloc {
    [NSNotificationCenter.defaultCenter removeObserver:self];
    if (_engine != nullptr) {
        es_doc_close(_engine);
        es_engine_destroy(_engine);
    }
    if (_backend != nullptr) {
        es_metal_backend_destroy(_backend);
    }
}

- (void)layoutSubviews {
    [super layoutSubviews];
    const CGFloat scale = self.window.screen.scale > 0 ? self.window.screen.scale : UIScreen.mainScreen.scale;
    self.contentScaleFactor = scale;
    CAMetalLayer* layer = static_cast<CAMetalLayer*>(self.layer);
    layer.drawableSize = CGSizeMake(self.bounds.size.width * scale, self.bounds.size.height * scale);
    [self render];
}

// Feuille entière, centrée dans la surface.
- (void)render {
    if (_engine == nullptr) {
        return;
    }
    const CGSize size = static_cast<CAMetalLayer*>(self.layer).drawableSize;
    if (size.width <= 0 || size.height <= 0) {
        return;
    }
    const float width = static_cast<float>(size.width);
    const float height = static_cast<float>(size.height);
    const float zoom = 0.95f * std::min(width, height) / static_cast<float>(kCanvasSide);
    const float side = zoom * static_cast<float>(kCanvasSide);
    const float view[9] = {zoom, 0.0f, (width - side) * 0.5f, 0.0f, zoom, (height - side) * 0.5f, 0.0f, 0.0f, 1.0f};
    es_render_full(_engine, view);
}

- (void)memoryWarning {
    if (_engine != nullptr) {
        es_trim(_engine, 2);
    }
    es_metal_backend_release_memory(_backend);
    [self render];
}

- (void)enteredBackground {
    if (_engine != nullptr) {
        es_doc_checkpoint(_engine);
    }
}

@end

@interface EsquisseAppDelegate : UIResponder <UIApplicationDelegate>
@property(nonatomic, strong) UIWindow* window;
@end

@implementation EsquisseAppDelegate

- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)launchOptions {
    UIViewController* controller = [[UIViewController alloc] init];
    controller.view = [[EsquisseCanvasView alloc] initWithFrame:UIScreen.mainScreen.bounds];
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
