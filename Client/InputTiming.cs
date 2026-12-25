using System;
using System.Diagnostics;
using BepInEx.Logging;
using EFT.InputSystem;
using HarmonyLib;
using UnityEngine;

namespace NativeFrameGen;

// The input manager and WaitForEndOfFrame both run on Unity's main thread.
// Observe the start of the input pass only. No buttons or axes are read.
internal static class InputTiming
{
    private static Harmony? _harmony;
    private static int _frame = -1;
    private static long _ticks;

    internal static void Install(Harmony harmony, ManualLogSource log)
    {
        try
        {
            harmony.Patch(AccessTools.DeclaredMethod(typeof(InputManager), nameof(InputManager.Update)),
                prefix: new HarmonyMethod(typeof(InputTiming), nameof(BeforeUpdate)));
            _harmony = harmony;
        }
        catch (Exception ex)
        {
            log.LogWarning($"Input-to-present timing unavailable. {ex.Message}");
        }
    }

    private static void BeforeUpdate()
    {
        int frame = Time.frameCount;
        if (frame == _frame) return;
        _ticks = Stopwatch.GetTimestamp();
        _frame = frame;
    }

    internal static float AgeMs(int frame) =>
        frame == _frame && _ticks != 0
            ? (float)((Stopwatch.GetTimestamp() - _ticks) * (1000.0 / Stopwatch.Frequency))
            : -1f;

    internal static void Uninstall()
    {
        _frame = -1;
        _ticks = 0;
        _harmony?.Unpatch(AccessTools.DeclaredMethod(typeof(InputManager), nameof(InputManager.Update)),
            AccessTools.DeclaredMethod(typeof(InputTiming), nameof(BeforeUpdate)));
        _harmony = null;
    }
}
