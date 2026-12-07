// Makes this app adopt UIKit's scene-based life cycle, which SDL2 does not.
//
// Apps built against the iOS 26 SDK and later must adopt UIScene or they are
// killed at launch:
//
//   Application failed to launch: UIScene life cycle is required for apps
//   built with this SDK.
//
// There is no opting out by lowering the deployment target -- the rule is
// about the SDK the binary was built against, not the OS it runs on. And
// there is no fix coming from SDL2: scene support landed in SDL3 and was not
// backported. So it is done here, in the app, rather than by carrying a patch
// against somebody else's SDL checkout.
//
// Three pieces, and all three are needed:
//
//   1. A category on SDLUIKitDelegate returning a different delegate class
//      name. This is not a trick -- SDL's own source says to do exactly this:
//      "when you subclass this appdelegate, make sure to add a category to
//      override this method and return the actual name of the delegate".
//
//   2. A subclass that answers the scene-session hook. Declaring
//      UIApplicationSceneManifest in Info.plist is not sufficient on its own:
//      the runtime checks that the live application delegate actually responds
//      to the connection hook. The manifest is there too, because Apple
//      documents both halves, and the two agree.
//
//   3. Somewhere for the picture to go. A UIWindow with no windowScene is a
//      window on no display, and SDL creates its windows the old way --
//      [[UIWindow alloc] initWithFrame:] and nothing else. Attaching them is
//      ds_attach_sdl_window_to_scene(), called from gl_window.cpp once the
//      window exists.
//
// Compiled without ARC, deliberately. SDL_SysWMinfo holds its UIWindow in a
// union, and ARC refuses to compile a union containing an object pointer.
// Nothing below owns anything, so manual retain/release costs nothing here.

#import <UIKit/UIKit.h>

#include <TargetConditionals.h>
#include <stddef.h>

#include <SDL.h>
#include <SDL_syswm.h>

// --- an SDL that survives a display going away ------------------------------
//
// SDL 2.30.11 and older crash the app the moment iOS takes a display away.
// UIKit_DelDisplay() releases the display's SDL_DisplayData and then calls
// SDL_DelVideoDisplay(), which SDL_free()s the same pointer again: a double
// free of an Objective-C object, found later by whatever touches the heap
// next -- usually inside SDL_PollEvent, since that is where the run loop
// delivers UIScreenDidDisconnectNotification.
//
// Folding an iPhone Duo is exactly that: one display leaves and the other
// takes over. SDL fixed it in 2.30.12 (it now clears the pointer before the
// second free), so anything older is refused here, at compile time, rather
// than found on a fold.
#if !SDL_VERSION_ATLEAST(2, 30, 12)
#error "This SDL crashes when a display goes away (folding an iPhone Duo). Build SDL 2.30.12 or newer; apple/README.md uses release-2.32.10."
#endif

// --- what SDL already has, redeclared ---------------------------------------
//
// SDL publishes no header for any of this: SDL_uikitappdelegate.h lives in
// SDL's source tree and is not installed. These name what is there at runtime
// so the compiler will let it be called and overridden, and they match SDL
// 2.32 exactly. A future SDL that changes them breaks this file at compile
// time, which is the right place to find out.
@interface SDLUIKitDelegate : NSObject <UIApplicationDelegate>
+ (id)sharedAppDelegate;
+ (NSString *)getAppDelegateClassName;
@end

@interface SDLUIKitDelegate (DualscreenLaunchHook)
// SDL's "stop preparing and run SDL_main". Its
// application:didFinishLaunchingWithOptions: schedules this for the next turn
// of the run loop, which may be before any scene has connected -- see below.
- (void)postFinishLaunch;
@end

// --- the two classes --------------------------------------------------------

@interface DualscreenSceneDelegate : UIResponder <UIWindowSceneDelegate>
@end

@interface DualscreenAppDelegate : SDLUIKitDelegate
// Called by the scene delegate once there is somewhere to draw.
- (void)dualscreenSceneConnected;
@end

#if !TARGET_OS_TV
// Read by the SDL main loop on the UIKit thread, after it pumps events.
static BOOL dualscreenSceneActive = NO;

int ds_ios_scene_is_active(void)
{
    return dualscreenSceneActive;
}
#endif

@implementation DualscreenSceneDelegate

- (void)scene:(UIScene *)scene
    willConnectToSession:(UISceneSession *)session
                 options:(UISceneConnectionOptions *)options
{
    (void)session;
    (void)options;
    if (![scene isKindOfClass:[UIWindowScene class]]) {
        return;
    }
    id delegate = [UIApplication sharedApplication].delegate;
    if ([delegate isKindOfClass:[DualscreenAppDelegate class]]) {
        [(DualscreenAppDelegate *)delegate dualscreenSceneConnected];
    }
}

#if !TARGET_OS_TV
- (void)sceneDidBecomeActive:(UIScene *)scene
{
    (void)scene;
    dualscreenSceneActive = YES;
}

- (void)sceneWillResignActive:(UIScene *)scene
{
    (void)scene;
    dualscreenSceneActive = NO;
}
#endif

@end

@implementation DualscreenAppDelegate {
    BOOL _sceneConnected;
    BOOL _mainDeferred;
}

- (UISceneConfiguration *)application:(UIApplication *)application
    configurationForConnectingSceneSession:(UISceneSession *)session
                                   options:(UISceneConnectionOptions *)options
{
    (void)application;
    (void)options;
    UISceneConfiguration *configuration =
        [UISceneConfiguration configurationWithName:@"Dualscreen"
                                        sessionRole:session.role];
    configuration.delegateClass = [DualscreenSceneDelegate class];
    return configuration;
}

#if !TARGET_OS_TV
// SDL asks this before it asks anything else.
//
// UIKit_GetSupportedOrientations() tries the application delegate first and
// only falls back to the Info.plist when the delegate does not answer. The
// plist does say all four -- but the fallback reaches them through
// UIApplication, and on a scene-based app that is a longer road than it used
// to be. Answering directly makes the road short, and this file is already
// the place where this app says how it wants to be run.
//
// Landscape both ways round, matching the plist exactly. A screen being
// streamed here is a television's shape or a handheld's, and neither is
// taller than it is wide -- so portrait bought nothing and cost a great deal:
// SDL 2 sizes its window through an API iOS 27 has made a no-op, and came out
// of every rotation believing something other than the truth. See the hint in
// companion/source/main.cpp for what that looked like.
//
// Not on tvOS, which does not turn over and has no such API.
- (UIInterfaceOrientationMask)application:(UIApplication *)application
    supportedInterfaceOrientationsForWindow:(UIWindow *)window
{
    (void)application;
    (void)window;
    return UIInterfaceOrientationMaskLandscape;
}
#endif

// SDL asks to run SDL_main as soon as the application has launched, which is
// not necessarily after a scene has connected. SDL_main creates the window
// almost immediately, and a window made before there is a scene to put it on
// never appears.
//
// So it waits. Nothing is skipped -- super's implementation runs in full, just
// once there is somewhere for it to draw. Either order works: if the scene
// arrives first this never defers at all.
- (void)postFinishLaunch
{
    if (!_sceneConnected) {
        _mainDeferred = YES;
        return;
    }
    [super postFinishLaunch];
}

- (void)dualscreenSceneConnected
{
    if (_sceneConnected) {
        return;
    }
    _sceneConnected = YES;
    if (_mainDeferred) {
        _mainDeferred = NO;
        // Next turn of the run loop rather than right here: SDL_main does not
        // return until the app is quitting, and this is inside scene
        // connection.
        [self performSelector:@selector(postFinishLaunch) withObject:nil afterDelay:0.0];
    }
}

@end

// SDL reads the delegate's name from here and hands it to UIApplicationMain.
//
// A category implementing a method its class already implements is ordinarily
// a mistake, and the compiler says so. Here it is the documented way in --
// SDL's own source says to override this method from a category -- and the
// method exists for no other purpose. Silenced narrowly, over these few lines
// only, so that the warning still means something everywhere else.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wobjc-protocol-method-implementation"

@implementation SDLUIKitDelegate (DualscreenAppDelegateName)

+ (NSString *)getAppDelegateClassName
{
    return @"DualscreenAppDelegate";
}

@end

#pragma clang diagnostic pop

// --- the picture is the window's shape, whatever SDL thinks ------------------
//
// SDL 2 sizes its view with UIKit_ComputeViewFrame(), and that function has an
// old iOS 10 workaround in it: when the app supports only landscape and the
// window covers the whole screen, any frame taller than it is wide is taken to
// be a mistake and turned on its side. This app supports only landscape, so on
// a phone that rotates as it is told the rule never fires.
//
// The iPhone Duo does not rotate as it is told. Its inner display gives an app
// a portrait window whatever the app says it supports -- Apple says outright
// that the full-screen and orientation settings do not stop the fold from
// resizing an app -- and SDL then turned
// the honest portrait frame into a landscape one: a view as wide as the window
// is tall, hanging off the right-hand edge, with the bottom of the window left
// black. That is exactly what the screenshot of the bug showed.
//
// So the view is given back the window's size every time UIKit lays it out.
// Only the size: SDL moves the origin up out of the way of the software
// keyboard, and that is left alone. SDL's own viewDidLayoutSubviews runs
// after this and reports the corrected size as SDL_WINDOWEVENT_RESIZED, so the
// GL drawable and the app's layout both follow without any change of theirs.
//
// SDL does not implement viewWillLayoutSubviews, so this adds a method rather
// than replacing one; it calls UIViewController's.
@interface SDL_uikitviewcontroller : UIViewController
@end

@implementation SDL_uikitviewcontroller (DualscreenFillTheWindow)

- (void)viewWillLayoutSubviews
{
    [super viewWillLayoutSubviews];
    UIView *view = self.view;
    UIView *container = view.superview;
    if (container == nil) {
        return;
    }
    CGSize want = container.bounds.size;
    CGRect frame = view.frame;
    if (frame.size.width != want.width || frame.size.height != want.height) {
        frame.size = want;
        view.frame = frame;
    }
}

@end

// --- which way up the person is holding it -----------------------------------
//
// Returns one of the ds::DisplayTurn values, as an int, because this file is
// Objective-C and that enum is C++. See motion.cpp, which is the only caller.
//
// Not on tvOS, which has no UIInterfaceOrientation at all -- the type and the
// property are marked unavailable there, not merely absent, so naming them is
// an error rather than a missing symbol. A television does not turn over, and
// motion.cpp does not call this there.
//
// UIWindowScene.interfaceOrientation, not UIApplication.statusBarOrientation:
// the latter is what SDL asks, and iOS 27 has made it a no-op that answers
// zero forever. That is the same API behind the window-size confusion this
// app locked its orientation to avoid.
//
// Apple's names for these are a trap. UIInterfaceOrientationLandscapeLeft
// means the home button is on the left, so the device's top edge points
// *right* -- the opposite of what the name reads like. The values returned
// here are named for where the top edge actually points, and the mapping is
// written out once, here, rather than reasoned about again at the other end.
#if !TARGET_OS_TV
int ds_ios_display_turn(void)
{
    for (UIScene *scene in [UIApplication sharedApplication].connectedScenes) {
        if (![scene isKindOfClass:[UIWindowScene class]]) {
            continue;
        }
        switch (((UIWindowScene *)scene).interfaceOrientation) {
            case UIInterfaceOrientationPortrait:
                return 0;  // DisplayTurn::None
            case UIInterfaceOrientationLandscapeLeft:
                return 1;  // DisplayTurn::TopToTheRight
            case UIInterfaceOrientationLandscapeRight:
                return 2;  // DisplayTurn::TopToTheLeft
            case UIInterfaceOrientationPortraitUpsideDown:
                return 3;  // DisplayTurn::UpsideDown
            default:
                return 0;
        }
    }
    return 0;
}
#endif  // !TARGET_OS_TV

// --- giving an SDL window somewhere to be ------------------------------------

void ds_attach_sdl_window_to_scene(SDL_Window *window)
{
    if (window == NULL) {
        return;
    }
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(window, &info) != SDL_TRUE) {
        return;
    }
    if (info.subsystem != SDL_SYSWM_UIKIT) {
        return;
    }
    UIWindow *uiwindow = info.info.uikit.window;
    if (uiwindow == nil || uiwindow.windowScene != nil) {
        return;
    }
    for (UIScene *scene in [UIApplication sharedApplication].connectedScenes) {
        if (![scene isKindOfClass:[UIWindowScene class]]) {
            continue;
        }
        uiwindow.windowScene = (UIWindowScene *)scene;
        // SDL made the window the size of the screen, which is not the size of
        // the scene on a display that gives this app less than all of itself,
        // or gives it a portrait window it never asked for -- see the view
        // controller category above. From here on UIKit keeps a scene's window
        // the scene's size; this is the one time it has to be told.
        uiwindow.frame = ((UIWindowScene *)scene).coordinateSpace.bounds;
        // SDL already called this once, before the window could be shown on
        // anything. It is idempotent and now it can do something.
        [uiwindow makeKeyAndVisible];
#if !TARGET_OS_TV
        // UIKit worked out which way up this scene goes before this window
        // existed, and nothing about attaching one makes it think again. Ask
        // it to, or the app is stuck in whichever orientation the device
        // happened to be in at launch.
        [uiwindow.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
#endif
        return;
    }
    SDL_Log("dualscreen: the window has no scene to attach to, so nothing will draw");
}
