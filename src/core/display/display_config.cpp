#include "display_config.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <limits>
#include <string_view>

namespace reburn::core::display {
namespace {

std::string TrimAscii(std::string_view value)
{
  std::size_t begin = 0;
  while (begin < value.size() &&
         std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
    ++begin;
  }

  std::size_t end = value.size();
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
    --end;
  }
  return std::string(value.substr(begin, end - begin));
}

std::string LowerAscii(std::string value)
{
  for (char &character : value) {
    character = static_cast<char>(
      std::tolower(static_cast<unsigned char>(character)));
  }
  return value;
}

std::string Unquote(std::string value)
{
  if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
    return value.substr(1, value.size() - 2);
  }
  return value;
}

bool ParseUnsigned(
  std::string_view raw,
  const char *name,
  std::uint32_t minimum,
  std::uint32_t maximum,
  std::uint32_t &destination,
  std::string &error
)
{
  const std::string value = TrimAscii(raw);
  if (value.empty()) {
    error = std::string(name) + " cannot be empty.";
    return false;
  }

  std::uint32_t parsed = 0;
  const auto result = std::from_chars(
    value.data(), value.data() + value.size(), parsed, 10);
  if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
      parsed < minimum || parsed > maximum) {
    error = std::string(name) + " must be an integer from " +
            std::to_string(minimum) + " to " + std::to_string(maximum) + ".";
    return false;
  }

  destination = parsed;
  return true;
}

bool ParseBool(
  std::string_view raw,
  const char *name,
  bool &destination,
  std::string &error
)
{
  const std::string value = LowerAscii(TrimAscii(raw));
  if (value == "1" || value == "true" || value == "yes" || value == "on") {
    destination = true;
    return true;
  }
  if (value == "0" || value == "false" || value == "no" || value == "off") {
    destination = false;
    return true;
  }

  error = std::string(name) + " must be true/false, on/off, yes/no, or 1/0.";
  return false;
}

bool ParseAspect(
  std::string_view raw,
  AspectMode &destination,
  std::string &error
)
{
  const std::string value = LowerAscii(TrimAscii(raw));
  if (value == "4:3" || value == "4x3" || value == "4/3") {
    destination = AspectMode::FourByThree;
    return true;
  }
  if (value == "16:9" || value == "16x9" || value == "16/9" ||
      value == "widescreen") {
    destination = AspectMode::SixteenByNine;
    return true;
  }
  if (value == "stretch" || value == "fill") {
    destination = AspectMode::Stretch;
    return true;
  }

  error = "REBURN_ASPECT must be 4:3, 16:9, or stretch.";
  return false;
}

} // namespace

DisplayConfigResult ParseDisplayConfig(const DisplayConfigInput &input)
{
  DisplayConfigResult result;
  const bool hasWidth = !TrimAscii(input.width).empty();
  const bool hasHeight = !TrimAscii(input.height).empty();
  if (hasWidth != hasHeight) {
    result.error =
      "REBURN_WIDTH and REBURN_HEIGHT must be supplied together.";
    return result;
  }

  if (hasWidth && !ParseUnsigned(
        input.width, "REBURN_WIDTH", 640, 7680,
        result.config.width, result.error)) {
    return result;
  }
  if (hasHeight && !ParseUnsigned(
        input.height, "REBURN_HEIGHT", 480, 4320,
        result.config.height, result.error)) {
    return result;
  }
  if (!TrimAscii(input.fullscreen).empty() && !ParseBool(
        input.fullscreen, "REBURN_FULLSCREEN",
        result.config.fullscreen, result.error)) {
    return result;
  }
  if (!TrimAscii(input.aspect).empty() && !ParseAspect(
        input.aspect, result.config.aspect, result.error)) {
    return result;
  }
  if (!TrimAscii(input.vsync).empty() && !ParseBool(
        input.vsync, "REBURN_VSYNC", result.config.vsync, result.error)) {
    return result;
  }
  if (!TrimAscii(input.fpsCap).empty()) {
    std::uint32_t parsedFpsCap = 0;
    if (!ParseUnsigned(
          input.fpsCap, "REBURN_FPS_CAP", 0, 240,
          parsedFpsCap, result.error)) {
      return result;
    }
    if (parsedFpsCap != 0 && parsedFpsCap < 30) {
      result.error = "REBURN_FPS_CAP must be 0 or an integer from 30 to 240.";
      return result;
    }
    result.config.fpsCap = parsedFpsCap;
  }

  return result;
}

DisplayConfigResult ParseDisplayConfigIni(std::string_view text)
{
  // A UTF-8 BOM is harmless in an editor-created INI, but would otherwise be
  // interpreted as part of the first section/key name.
  if (text.size() >= 3 &&
      static_cast<unsigned char>(text[0]) == 0xEF &&
      static_cast<unsigned char>(text[1]) == 0xBB &&
      static_cast<unsigned char>(text[2]) == 0xBF) {
    text.remove_prefix(3);
  }

  std::string section;
  std::string width;
  std::string height;
  std::string fullscreen;
  std::string aspect;
  std::string vsync;
  std::string fpsCap;
  std::size_t lineNumber = 0;
  std::size_t offset = 0;

  while (offset <= text.size()) {
    ++lineNumber;
    const std::size_t lineEnd = text.find('\n', offset);
    const std::size_t length = lineEnd == std::string_view::npos
      ? text.size() - offset
      : lineEnd - offset;
    std::string line = TrimAscii(text.substr(offset, length));
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
      line = TrimAscii(line);
    }

    if (!line.empty() && line.front() != ';' && line.front() != '#') {
      if (line.front() == '[') {
        if (line.back() != ']') {
          return {
            {},
            "reburn3.ini line " + std::to_string(lineNumber) +
              " has an unterminated section."
          };
        }
        section = LowerAscii(TrimAscii(
          std::string_view(line).substr(1, line.size() - 2)));
      } else if (section.empty() || section == "display" ||
                 section == "reburn") {
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos) {
          return {
            {},
            "reburn3.ini line " + std::to_string(lineNumber) +
              " must contain key=value."
          };
        }

        const std::string key = LowerAscii(TrimAscii(
          std::string_view(line).substr(0, equals)));
        const std::string value = Unquote(TrimAscii(
          std::string_view(line).substr(equals + 1)));
        if (key == "width") {
          width = value;
        } else if (key == "height") {
          height = value;
        } else if (key == "fullscreen") {
          fullscreen = value;
        } else if (key == "aspect") {
          aspect = value;
        } else if (key == "vsync") {
          vsync = value;
        } else if (key == "fps_cap" || key == "fpscap" ||
                   key == "fps-cap") {
          fpsCap = value;
        }
      }
    }

    if (lineEnd == std::string_view::npos) {
      break;
    }
    offset = lineEnd + 1;
  }

  return ParseDisplayConfig({
    width,
    height,
    fullscreen,
    aspect,
    vsync,
    fpsCap,
  });
}

IntRect ComputeAspectFitRect(
  int containerWidth,
  int containerHeight,
  AspectMode aspect
) noexcept
{
  if (containerWidth <= 0 || containerHeight <= 0) {
    return {};
  }
  if (aspect == AspectMode::Stretch) {
    return {0, 0, containerWidth, containerHeight};
  }

  const std::int64_t aspectWidth = aspect == AspectMode::SixteenByNine
    ? 16
    : 4;
  const std::int64_t aspectHeight = aspect == AspectMode::SixteenByNine
    ? 9
    : 3;
  const std::int64_t containerW = containerWidth;
  const std::int64_t containerH = containerHeight;

  std::int64_t width = containerW;
  std::int64_t height = containerH;
  if (containerW * aspectHeight > containerH * aspectWidth) {
    width = (containerH * aspectWidth) / aspectHeight;
  } else {
    height = (containerW * aspectHeight) / aspectWidth;
  }

  width = std::max<std::int64_t>(1, width);
  height = std::max<std::int64_t>(1, height);
  const int left = static_cast<int>((containerW - width) / 2);
  const int top = static_cast<int>((containerH - height) / 2);
  return {
    left,
    top,
    left + static_cast<int>(width),
    top + static_cast<int>(height),
  };
}

} // namespace reburn::core::display
