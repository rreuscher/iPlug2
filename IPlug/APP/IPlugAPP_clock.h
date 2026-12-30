/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

/** @file R2Pins (MasterK): the clock of a standalone app that only does MIDI (APP_MIDI_ONLY). It calls the plug-in at a fixed
 * rate from a thread of its own, so that the app needs no audio device. */

#include <atomic>
#include <functional>
#include <thread>

class IPlugAPPClock
{
public:
  ~IPlugAPPClock() { Stop(); }

  /** Calls tick every periodSeconds, on average exactly: a late call is followed by the ones that were missed. After a longer
   * stop (the computer slept) it goes on from there. Also keeps the system from slowing the app down in the background, and
   * from going to sleep, as an audio stream would. */
  void Start(double periodSeconds, std::function<void()> tick);
  /** After it returns, tick is not called any more */
  void Stop();

  /** Nanoseconds of the clock that Start() uses */
  static double Now();

private:
  void Run(double periodNs);

  std::function<void()> mTick;
  std::thread mThread;
  std::atomic<bool> mStop {false};
  void* mActivity = nullptr; // macOS: NSProcessInfo activity
};
