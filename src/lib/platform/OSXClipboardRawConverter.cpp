// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "platform/OSXClipboardRawConverter.h"

#include <ImageIO/ImageIO.h>

namespace deskflow::osx {

std::string convertImage(const std::string &data, CFStringRef outputType)
{
  std::string result;
  if (data.empty())
    return result;

  CFDataRef input = CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(data.data()), data.size());
  if (input == nullptr)
    return result;
  CGImageSourceRef source = CGImageSourceCreateWithData(input, nullptr);
  CFRelease(input);
  if (source == nullptr)
    return result;

  if (CGImageSourceGetCount(source) > 0) {
    CFMutableDataRef output = CFDataCreateMutable(kCFAllocatorDefault, 0);
    CGImageDestinationRef destination = CGImageDestinationCreateWithData(output, outputType, 1, nullptr);
    if (destination != nullptr) {
      CGImageDestinationAddImageFromSource(destination, source, 0, nullptr);
      if (CGImageDestinationFinalize(destination))
        result.assign(reinterpret_cast<const char *>(CFDataGetBytePtr(output)), CFDataGetLength(output));
      CFRelease(destination);
    }
    CFRelease(output);
  }
  CFRelease(source);
  return result;
}

} // namespace deskflow::osx

std::string OSXClipboardTiffPngConverter::fromIClipboard(const std::string &png) const
{
  return deskflow::osx::convertImage(png, CFSTR("public.tiff"));
}

std::string OSXClipboardTiffPngConverter::toIClipboard(const std::string &tiff) const
{
  return deskflow::osx::convertImage(tiff, CFSTR("public.png"));
}
