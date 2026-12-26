#import "MWMSpeedCameraWarner.h"
#import "MWMLocationManager.h"
#import "MWMLocationObserver.h"
#import "MWMNavigationDashboardManager.h"
#import "MWMRouter.h"
#import "MWMSpeedCameraInfo+CPP.h"
#import "MWMTextToSpeech.h"
#import "SwiftBridge.h"
#import "location_util.h"

#include <CoreApi/Framework.h>

namespace
{
// A camera shown without a fresh position would have a wrong distance.
NSTimeInterval constexpr kMaxLocationAge = 3.0;
}  // namespace

@interface MWMSpeedCameraWarner () <MWMLocationObserver>

@property(copy, nonatomic, readonly) MWMSpeedCameraUpdateBlock updateBlock;
@property(nonatomic) BOOL isStarted;
@property(nonatomic) BOOL isTracking;

@end

@implementation MWMSpeedCameraWarner

- (instancetype)initWithUpdateBlock:(MWMSpeedCameraUpdateBlock)updateBlock
{
  self = [super init];
  if (self)
  {
    _updateBlock = [updateBlock copy];
    [NSNotificationCenter.defaultCenter addObserver:self
                                           selector:@selector(stopTracking)
                                               name:UIApplicationWillResignActiveNotification
                                             object:nil];
  }
  return self;
}

- (void)start
{
  if (self.isStarted)
    return;
  self.isStarted = YES;
  [MWMLocationManager addObserver:self];
}

- (void)stop
{
  if (!self.isStarted)
    return;
  self.isStarted = NO;
  [MWMLocationManager removeObserver:self];
  [self stopTracking];
}

- (void)stopTracking
{
  if (self.isTracking)
  {
    self.isTracking = NO;
    GetFramework().GetRoutingManager().StopSpeedCamerasWithoutRoute();
  }
  [self showSpeedCamera:nil];
}

- (BOOL)canWarn
{
  return self.isStarted && UIApplication.sharedApplication.applicationState == UIApplicationStateActive &&
         ![MWMRouter isRoutingActive] && ![MWMCarPlayService shared].isHostingMapOnCarScreen;
}

- (void)showSpeedCamera:(MWMSpeedCameraInfo *)speedCamera
{
  SEL const hideSelector = @selector(hideOutdatedSpeedCamera);
  [NSObject cancelPreviousPerformRequestsWithTarget:self selector:hideSelector object:nil];
  if (speedCamera)
    [self performSelector:hideSelector withObject:nil afterDelay:kMaxLocationAge];
  self.updateBlock(speedCamera);
}

- (void)hideOutdatedSpeedCamera
{
  self.updateBlock(nil);
}

#pragma mark - MWMLocationObserver

- (void)onLocationUpdate:(CLLocation *)location
{
  if (![self canWarn])
  {
    [self stopTracking];
    return;
  }

  if ([MWMLocationManager isLastLocationPredicted] || -location.timestamp.timeIntervalSinceNow > kMaxLocationAge)
    return;

  self.isTracking = YES;
  auto const info = location_util::gpsInfoFromLocation(location, location::EAppleNative);
  auto const warnings = GetFramework().GetRoutingManager().UpdateSpeedCamerasWithoutRoute(info);

  // The route planning panel takes the place of the banner.
  BOOL const isPlanning = [MWMNavigationDashboardManager sharedManager].state != MWMNavigationDashboardStateHidden;
  [self showSpeedCamera:isPlanning ? nil : MWMBuildSpeedCameraInfo(warnings.m_alert)];

  NSMutableArray<NSString *> * voice = [NSMutableArray arrayWithCapacity:warnings.m_voice.size()];
  for (auto const & text : warnings.m_voice)
    [voice addObject:@(text.c_str())];
  [[MWMTextToSpeech tts] playSpeedCameraVoice:voice beep:warnings.m_beep];
}

@end
