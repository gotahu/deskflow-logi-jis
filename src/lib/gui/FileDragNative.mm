// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "FileDragNative.h"
#import <Cocoa/Cocoa.h>
bool fileDragLeftDown() { return ([NSEvent pressedMouseButtons] & 1) != 0; }
QStringList fileDragNativeFiles()
{
  NSPasteboard *board = [NSPasteboard pasteboardWithName:NSPasteboardNameDrag];
  static NSInteger previous = [board changeCount];
  if (!fileDragLeftDown()) { previous = [board changeCount]; return {}; }
  if (previous == [board changeCount]) return {};
  previous = [board changeCount];
  NSArray *urls = [board readObjectsForClasses:@[[NSURL class]]
                                      options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
  QStringList paths;
  for (NSURL *url in urls) {
    if ([url isFileURL]) paths.append(QString::fromUtf8([[url path] UTF8String]));
  }
  return paths;
}

namespace {
NSString *const kClipboardFilesMarker = @"com.deskflow.clipboard-files";
}
ClipboardFiles clipboardNativeFiles()
{
  @autoreleasepool {
    NSPasteboard *board = [NSPasteboard generalPasteboard];
    ClipboardFiles result;
    result.sequence = [board changeCount];
    result.fromDeskflow = [board availableTypeFromArray:@[ kClipboardFilesMarker ]] != nil;
    NSArray *urls = [board readObjectsForClasses:@[ [NSURL class] ]
                                         options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    for (NSURL *url in urls) {
      if ([url isFileURL]) result.paths.append(QString::fromUtf8([[url path] UTF8String]));
    }
    return result;
  }
}
bool setClipboardNativeFiles(const QStringList &paths)
{
  if (paths.isEmpty()) return false;
  @autoreleasepool {
    NSMutableArray *items = [NSMutableArray arrayWithCapacity:paths.size()];
    for (qsizetype i = 0; i < paths.size(); ++i) {
      NSPasteboardItem *item = [[NSPasteboardItem new] autorelease];
      NSURL *url = [NSURL fileURLWithPath:paths.at(i).toNSString()];
      [item setString:[url absoluteString] forType:NSPasteboardTypeFileURL];
      if (i == 0) [item setData:[NSData data] forType:kClipboardFilesMarker];
      [items addObject:item];
    }
    NSPasteboard *board = [NSPasteboard generalPasteboard];
    [board clearContents];
    return [board writeObjects:items];
  }
}
