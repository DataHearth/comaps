#pragma once

#import "MWMSpeedCameraInfo.h"

#ifdef __cplusplus
#include "routing/speed_camera.hpp"

#include <optional>

MWMSpeedCameraInfo * _Nullable MWMBuildSpeedCameraInfo(std::optional<routing::SpeedCameraAlert> const & alert);
#endif
