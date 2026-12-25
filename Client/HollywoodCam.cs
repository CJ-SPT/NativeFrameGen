using System;
using System.Reflection;
using BepInEx.Bootstrap;
using BepInEx.Logging;
using EFT;
using UnityEngine;

namespace NativeFrameGen;

// HollywoodCam moves the existing raid camera. Only its local player
// component authorizes third-person capture, never a spectator camera.
internal sealed class HollywoodCam(Type viewType)
{
    internal const string Id = "com.janky.hollywoodcam";

    internal static Type? ResolveView(Assembly assembly)
    {
        var type = assembly.GetType("HollywoodCam.ThirdPersonView");
        return type != null && typeof(MonoBehaviour).IsAssignableFrom(type) ? type : null;
    }

    internal static HollywoodCam? Detect(ManualLogSource log)
    {
        try
        {
            if (!Chainloader.PluginInfos.TryGetValue(Id, out var info) || !info.Instance) return null;
            if (ResolveView(info.Instance.GetType().Assembly) is { } type)
            {
                log.LogInfo($"HollywoodCam {info.Metadata.Version} detected. Third-person capture available.");
                return new HollywoodCam(type);
            }
            log.LogWarning("HollywoodCam camera component missing. Using first-person capture only.");
        }
        catch (Exception ex) { log.LogWarning($"HollywoodCam detection failed. {ex.Message}"); }
        return null;
    }

    internal static bool Allows(EPointOfView pov, bool alive, bool activeView) =>
        alive && (pov == EPointOfView.FirstPerson || (pov == EPointOfView.ThirdPerson && activeView));

    internal bool TryRead(Player player, out bool thirdPerson)
    {
        thirdPerson = false;
        // HollywoodCam temporarily reports first person via Player.PointOfView
        // during its visual pass. The body keeps the actual perspective.
        if (!player || player.PlayerBody?.PointOfView is not { } bodyView) return false;
        var pov = bodyView.Value;
        thirdPerson = pov == EPointOfView.ThirdPerson;
        // The component is destroyed on death and disposal. Never hold the
        // player's view (and its raid objects) across a raid boundary.
        var view = thirdPerson ? player.GetComponent(viewType) as Behaviour : null;
        return Allows(pov, player.HealthController?.IsAlive == true,
            view && view!.isActiveAndEnabled);
    }
}
