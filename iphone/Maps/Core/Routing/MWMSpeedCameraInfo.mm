#import "MWMSpeedCameraInfo+CPP.h"

#include "platform/distance.hpp"

@implementation MWMSpeedCameraInfo

- (instancetype)initWithDistance:(NSString *)distance
                   distanceUnits:(NSString *)distanceUnits
                        limitMps:(double)limitMps
                   limitExceeded:(BOOL)limitExceeded
{
  self = [super init];
  if (self)
  {
    _distance = [distance copy];
    _distanceUnits = [distanceUnits copy];
    _limitMps = limitMps;
    _limitExceeded = limitExceeded;
  }
  return self;
}

@end

MWMSpeedCameraInfo * MWMBuildSpeedCameraInfo(std::optional<routing::SpeedCameraAlert> const & alert)
{
  if (!alert)
    return nil;

  auto const distance = platform::Distance::CreateFormatted(alert->m_distanceM);
  return [[MWMSpeedCameraInfo alloc] initWithDistance:@(distance.GetDistanceString().c_str())
                                        distanceUnits:@(distance.GetUnitsString().c_str())
                                             limitMps:alert->m_limitMps
                                        limitExceeded:alert->m_limitExceeded];
}
