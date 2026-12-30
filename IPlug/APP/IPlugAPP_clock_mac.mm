/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#import <Foundation/Foundation.h>

// R2Pins (MasterK): macOS slows the timers of an app in the background (App Nap) and lets the computer sleep when only MIDI keys
// are played. While the clock runs it may do neither
void* IPlugAPPClockBeginActivity()
{
  id activity = [[NSProcessInfo processInfo] beginActivityWithOptions:(NSActivityUserInitiated | NSActivityLatencyCritical)
                                                               reason:@"Playing MIDI"];
  return (void*) CFBridgingRetain(activity);
}

void IPlugAPPClockEndActivity(void* activity)
{
  id a = CFBridgingRelease(activity);
  [[NSProcessInfo processInfo] endActivity:a];
}
