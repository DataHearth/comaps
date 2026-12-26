#import <Foundation/Foundation.h>

@class MWMSpeedCameraInfo;

NS_ASSUME_NONNULL_BEGIN

typedef void (^MWMSpeedCameraUpdateBlock)(MWMSpeedCameraInfo * _Nullable speedCamera);

/// Warns about the speed cameras ahead while the map is on the phone's screen and there is no route.
/// With a route, MWMRouter does it.
@interface MWMSpeedCameraWarner : NSObject

/// @param updateBlock Called with the camera to show, or nil when there is none.
- (instancetype)initWithUpdateBlock:(MWMSpeedCameraUpdateBlock)updateBlock NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

- (void)start;
- (void)stop;

@end

NS_ASSUME_NONNULL_END
