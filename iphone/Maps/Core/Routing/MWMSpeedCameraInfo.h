#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

/// The speed camera the user is approaching.
@interface MWMSpeedCameraInfo : NSObject

@property(copy, nonatomic, readonly) NSString * distance;
@property(copy, nonatomic, readonly) NSString * distanceUnits;
/// Negative if the limit is unknown.
@property(nonatomic, readonly) double limitMps;
@property(nonatomic, readonly) BOOL limitExceeded;

- (instancetype)initWithDistance:(NSString *)distance
                   distanceUnits:(NSString *)distanceUnits
                        limitMps:(double)limitMps
                   limitExceeded:(BOOL)limitExceeded NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

NS_ASSUME_NONNULL_END
