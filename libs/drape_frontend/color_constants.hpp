#pragma once

#include "drape/color.hpp"

#include <cstdint>
#include <map>
#include <string>

namespace df
{
using ColorConstant = std::string;

inline std::string const kTransitColorPrefix = "transit_";
inline std::string const kTransitTextPrefix = "text_";
inline std::string const kTransitLinePrefix = "line_";

dp::Color GetColorConstant(ColorConstant const & constant);
std::map<std::string, dp::Color> const & GetTransitClearColors();
void LoadTransitColors();

ColorConstant GetTransitColorName(ColorConstant const & localName);
ColorConstant GetTransitTextColorName(ColorConstant const & localName);
// For a color that no style names, the same by day and by night. The bits above the 24 lower ones are ignored.
ColorConstant GetRgbColorName(uint32_t rgb);
// The second one is for the dark styles of the map.
ColorConstant GetRgbColorName(uint32_t rgb, uint32_t nightRgb);
}  //  namespace df
